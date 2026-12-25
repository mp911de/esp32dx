#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	int use = next_real(block, at);
	if (!op_is(op, IR_OP_FLAGS_ALL) || use < 0) {
		return 0;
	}
	const IrOp* mask = &block->op[use];
	if (!op_is(mask, IR_OP_AND) || op_width(mask) != 32 ||
		!same_arg(op_src(mask), op_dest(op)) || !equals(op_src2(mask), 1)) {
		return 0;
	}
	if (!is_single_use(block, at, use) || !stays_in_insn(block, use, at)) {
		return 0;
	}
	if (!op_replace(ir, block, at,
					OP(IR_OP_FLAGS_C, *op_dest(mask), *op_cc_dst(op),
					   *op_cc_src(op), *op_cc_src2(op), *op_cc_op(op)))) {
		return -1;
	}
	op_remove(block, use);
	return 1;
}

PASS_CHANGE_OPS(qemu_carry_only, "qemu-carry-only", "QEMU-25", rewrite,
				RESUME_START);
