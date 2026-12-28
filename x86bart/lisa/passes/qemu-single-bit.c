#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	int use = next_real(block, at), pos = 0;
	uint64_t mask = 0;
	if (!op_is(op, IR_OP_AND) || op_width(op) != 32 || use < 0 ||
		!is_const(op_src2(op), &mask)) {
		return CHANGE_NONE;
	}
	if (!mask || mask & (mask - 1) || mask >> 32) {
		return CHANGE_NONE;
	}
	const IrOp* test = &block->op[use];
	if (!op_is(test, IR_OP_SETCOND) || op_width(test) != 32 ||
		!arg_is(op_cond(test), ARG_COND(IR_NE))) {
		return CHANGE_NONE;
	}
	if (!same_arg(op_src(test), op_dest(op)) || !equals(op_src2(test), 0) ||
		!is_only_use_on_straight_path(block, at, use)) {
		return CHANGE_NONE;
	}
	if (!stays_in_insn(block, use, at)) {
		return CHANGE_NONE;
	}
	while (!(mask >> pos & 1)) {
		pos++;
	}
	if (!op_replace(ir, block, at,
					OP(IR_OP_EXTRACT, ARG_NUM(32), *op_dest(test), *op_src(op),
					   ARG_NUM(pos), ARG_NUM(1)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, use);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(qemu_single_bit, "qemu-single-bit", "QEMU-38", rewrite,
				RESUME_START);
