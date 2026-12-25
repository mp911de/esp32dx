#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	if (!op_is(op, IR_OP_MOV) || (!is_temp_or_reg(op_src(op)))) {
		return 0;
	}
	int j = find_only_reader(block, i);
	if (j < 0 || !unwritten_between(block, i, j, op_src(op))) {
		return 0;
	}
	if (op_writes(&block->op[j], op_dest(op))) {
		return 0;
	}
	if (!op_substitute(ir, block, j, op_dest(op), op_src(op))) {
		return -1;
	}
	op_remove(block, i);
	return 1;
}

PASS_CHANGE_OPS(celio_register_shuttle, "celio-register-shuttle", "CELIO-66",
				rewrite, RESUME_SAME);
