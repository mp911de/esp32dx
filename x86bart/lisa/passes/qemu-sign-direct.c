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
		!equals(op_src2(mask), 0x80) ||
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
	if (cc_op < CC_OP_MULB || cc_op > CC_OP_SARQ ||
		((cc_op - CC_OP_MULB) & 3) == 3) {
		return CHANGE_NONE;
	}
	if (same_arg(op_dest(all), op_cc_dst(all)) ||
		!unwritten_through_plain(block, def, bit, op_cc_dst(all))) {
		return CHANGE_NONE;
	}
	static const IrOpcode ext[] = {IR_OP_SEXT8, IR_OP_SEXT16, IR_OP_MOV};
	if (!op_replace(ir, block, at,
					OP(IR_OP_BRCOND, ARG_NUM(32), ARG_COND(set ? IR_LT : IR_GE),
					   *op_src(op), ARG_CONST(0x0), *op_target(op)))) {
		return CHANGE_FAILED;
	}
	return op_replace(ir, block, bit,
					  OP(ext[(cc_op - CC_OP_MULB) & 3], ARG_NUM(32),
						 *op_dest(mask), *op_cc_dst(all)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_sign_direct, "qemu-sign-direct", "QEMU-27", rewrite,
				RESUME_START);
