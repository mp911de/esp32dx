#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	uint64_t addr = 0;
	if (!op_is(op, IR_OP_MOV) || op_width(op) != 32 ||
		!is_const(op_src(op), &addr)) {
		return 0;
	}
	int j = find_only_reader(block, i);
	if (j < 0) {
		return 0;
	}
	const IrOp* use = &block->op[j];
	if (!op_is(use, IR_OP_LOAD) || use->n != 4) {
		return 0;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_LOAD, ARG_NUM(op_width(use)), *op_dest(use),
					   *op_src(op), *op_size_arg(use)))) {
		return -1;
	}
	op_remove(block, i);
	return 1;
}

PASS_CHANGE_OPS(celio_static_load, "celio-static-load", "CELIO-30", rewrite,
				RESUME_SAME);
