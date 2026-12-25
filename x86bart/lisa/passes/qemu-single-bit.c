#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	int use = next_real(block, at), pos = 0;
	uint64_t mask = 0;
	if (!op_is(op, IR_OP_AND) || op_width(op) != 32 || use < 0 ||
		!is_const(op_src2(op), &mask)) {
		return 0;
	}
	if (!mask || mask & (mask - 1) || mask >> 32) {
		return 0;
	}
	const IrOp* test = &block->op[use];
	if (!op_is(test, IR_OP_SETCOND) || op_width(test) != 32 ||
		!arg_is(op_cond(test), ARG_COND(IR_NE))) {
		return 0;
	}
	if (!same_arg(op_src(test), op_dest(op)) || !equals(op_src2(test), 0) ||
		!is_single_use(block, at, use)) {
		return 0;
	}
	if (!stays_in_insn(block, use, at)) {
		return 0;
	}
	while (!(mask >> pos & 1)) {
		pos++;
	}
	if (!op_replace(ir, block, at,
					OP(IR_OP_EXTRACT, ARG_NUM(32), *op_dest(test), *op_src(op),
					   ARG_NUM(pos), ARG_NUM(1)))) {
		return -1;
	}
	op_remove(block, use);
	return 1;
}

PASS_CHANGE_OPS(qemu_single_bit, "qemu-single-bit", "QEMU-38", rewrite,
				RESUME_START);
