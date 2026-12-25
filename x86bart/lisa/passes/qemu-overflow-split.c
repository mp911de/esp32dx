#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_BRCOND) || op_width(op) != 32 ||
		!equals(op_src2(op), 0)) {
		return 0;
	}
	int bit = find_writer_through_plain(block, at, op_src(op));
	if ((!arg_is(op_cond(op), ARG_COND(IR_NE)) &&
		 !arg_is(op_cond(op), ARG_COND(IR_EQ))) ||
		bit < 0) {
		return 0;
	}
	const IrOp* mask = &block->op[bit];
	if (!op_is(mask, IR_OP_AND) || op_width(mask) != 32 ||
		!equals(op_src2(mask), 0x800) || !is_single_use(block, bit, at)) {
		return 0;
	}
	int def = find_writer_through_plain(block, bit, op_src(mask));
	if (def < 0) {
		return 0;
	}
	const IrOp* all = &block->op[def];
	if (!op_is(all, IR_OP_FLAGS_ALL) || !is_const(op_cc_op(all), &cc_op)) {
		return 0;
	}
	if (cc_op != CC_OP_ADCOX || same_arg(op_dest(all), op_cc_src2(all)) ||
		!unwritten_through_plain(block, def, bit, op_cc_src2(all))) {
		return 0;
	}
	return op_replace(ir, block, bit,
					  OP(IR_OP_AND, ARG_NUM(32), *op_dest(mask),
						 *op_cc_src2(all), ARG_CONST(0x1)))
			   ? 1
			   : -1;
}

PASS_CHANGE_OPS(qemu_overflow_split, "qemu-overflow-split", "QEMU-29", rewrite,
				RESUME_START);
