#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_BRCOND) || op_width(op) != 32 ||
		!equals(op_src2(op), 0)) {
		return CHANGE_NONE;
	}
	int bit = find_writer_through_plain(block, at, op_src(op));
	if ((!arg_is(op_cond(op), ARG_COND(IR_NE)) &&
		 !arg_is(op_cond(op), ARG_COND(IR_EQ))) ||
		bit < 0) {
		return CHANGE_NONE;
	}
	const IrOp* mask = &block->op[bit];
	if (!op_is(mask, IR_OP_AND) || op_width(mask) != 32 ||
		!equals(op_src2(mask), 0x800) ||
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
	if (cc_op != CC_OP_ADCOX || same_arg(op_dest(all), op_cc_src2(all)) ||
		!unwritten_through_plain(block, def, bit, op_cc_src2(all))) {
		return CHANGE_NONE;
	}
	return op_replace(ir, block, bit,
					  OP(IR_OP_AND, ARG_NUM(32), *op_dest(mask),
						 *op_cc_src2(all), ARG_CONST(0x1)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_overflow_after_rotate, "qemu-overflow-after-rotate",
				"QEMU-29", rewrite, RESUME_START);
