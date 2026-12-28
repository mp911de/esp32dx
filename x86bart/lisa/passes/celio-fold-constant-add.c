#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	uint64_t high = 0, low = 0;
	if (!op_is(op, IR_OP_MOV) || !is_const(op_src(op), &high)) {
		return CHANGE_NONE;
	}
	int j = find_only_reader(block, i), w = op_width(op);
	if (j < 0) {
		return CHANGE_NONE;
	}
	const IrOp* use = &block->op[j];
	if (!op_is(use, IR_OP_ADD) || op_width(use) != w ||
		!same_arg(op_src(use), op_dest(op)) || !is_const(op_src2(use), &low)) {
		return CHANGE_NONE;
	}
	if (!replace_with_const(ir, block, j, w, op_dest(use), high + low)) {
		return CHANGE_FAILED;
	}
	op_remove(block, i);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(celio_fold_constant_add, "celio-fold-constant-add", "CELIO-28",
				rewrite, RESUME_SAME);
