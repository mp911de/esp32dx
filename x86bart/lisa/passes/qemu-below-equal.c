#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_BRCOND) || op_width(op) != 32 ||
		!equals(op_src2(op), 0)) {
		return CHANGE_NONE;
	}
	bool set = arg_is(op_cond(op), ARG_COND(IR_NE));
	int bit = find_writer_through_plain(block, at, op_src(op));
	if ((!set && !arg_is(op_cond(op), ARG_COND(IR_EQ))) || bit < 0) {
		return CHANGE_NONE;
	}
	const IrOp* mask = &block->op[bit];
	if (!op_is(mask, IR_OP_AND) || op_width(mask) != 32 ||
		!equals(op_src2(mask), 0x41) ||
		!is_only_use_on_straight_path(block, bit, at)) {
		return CHANGE_NONE;
	}
	int def = find_writer_through_plain(block, bit, op_src(mask));
	if (def < 0) {
		return CHANGE_NONE;
	}
	const IrOp* all = &block->op[def];
	if (!op_is(all, IR_OP_FLAGS_ALL) || !is_const(op_cc_op(all), &cc_op)) {
		return CHANGE_NONE;
	}
	int t = first_free_temp(block, 2);
	if (cc_op < CC_OP_SUBB || cc_op > CC_OP_SUBL || t < 0) {
		return CHANGE_NONE;
	}
	const IrArg dest = *op_cc_dst(all), value = *op_cc_src(all);
	static const IrOpcode ext[] = {IR_OP_ZEXT8, IR_OP_ZEXT16, IR_OP_MOV};
	int size = (int)cc_op - CC_OP_SUBB;
	bool done = op_replace(
		ir, block, at,
		OP(IR_OP_BRCOND, ARG_NUM(32), ARG_COND(set ? IR_LEU : IR_GTU),
		   ARG_TEMP(t, 0), ARG_TEMP(t + 1, 0), *op_target(op)));
	op_remove(block, bit);
	done = done &&
		   op_insert(ir, block, def,
					 OP(ext[size], ARG_NUM(32), ARG_TEMP(t + 1, 0), value));
	if (size < 2) {
		done = done && op_insert(ir, block, def,
								 OP(ext[size], ARG_NUM(32), ARG_TEMP(t, 0),
									ARG_TEMP(t, 0)));
	}
	return done && op_insert(
					   ir, block, def,
					   OP(IR_OP_ADD, ARG_NUM(32), ARG_TEMP(t, 0), dest, value))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_below_equal, "qemu-below-equal", "QEMU-30", rewrite,
				RESUME_START);
