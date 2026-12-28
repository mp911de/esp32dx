#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	uint64_t addr = 0;
	if (!op_is(op, IR_OP_MOV) || op_width(op) != 32 ||
		!is_const(op_src(op), &addr)) {
		return CHANGE_NONE;
	}
	int j = find_only_reader(block, i);
	if (j < 0) {
		return CHANGE_NONE;
	}
	const IrOp* use = &block->op[j];
	if (!op_is(use, IR_OP_LOAD) || use->n != 4) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_LOAD, ARG_NUM(op_width(use)), *op_dest(use),
					   *op_src(op), *op_size_arg(use)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, i);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(celio_static_load, "celio-static-load", "CELIO-30", rewrite,
				RESUME_SAME);
