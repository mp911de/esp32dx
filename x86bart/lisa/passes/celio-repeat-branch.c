#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	if (!op_is(op, IR_OP_BRCOND)) {
		return CHANGE_NONE;
	}
	int branch = i + 1;
	while (branch < block->nop && !op_is(&block->op[branch], IR_OP_BRCOND)) {
		branch++;
	}
	if (branch == block->nop || !straight_between(block, i, branch)) {
		return CHANGE_NONE;
	}
	const IrOp* use = &block->op[branch];
	if (op_width(use) != op_width(op) || !same_arg(op_src(use), op_src(op)) ||
		!same_arg(op_src2(use), op_src2(op))) {
		return CHANGE_NONE;
	}
	if (!unwritten_between(block, i, branch, op_src(op)) ||
		!unwritten_between(block, i, branch, op_src2(op))) {
		return CHANGE_NONE;
	}
	const IrArg* other = cond_inverse(op_cond(op));
	if (same_arg(op_cond(use), op_cond(op))) {
		op_remove(block, branch);
		return CHANGE_DONE;
	}
	if (!other || !same_arg(op_cond(use), other)) {
		return CHANGE_NONE;
	}
	return op_replace(ir, block, branch, OP(IR_OP_BR, *op_target(use)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(celio_repeat_branch, "celio-repeat-branch", "CELIO-65", rewrite,
				RESUME_SAME);
