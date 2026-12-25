#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	if (!op_is(op, IR_OP_SETCOND)) {
		return 0;
	}
	int j = find_only_reader(block, i);
	if (j < 0) {
		return 0;
	}
	const IrOp* use = &block->op[j];
	uint64_t zero = 0;
	if (!op_is(use, IR_OP_BRCOND) || !same_arg(op_src(use), op_dest(op)) ||
		!is_const(op_src2(use), &zero) || zero) {
		return 0;
	}
	const IrArg* cond = op_cond(op);
	if (arg_is(op_cond(use), ARG_COND(IR_EQ))) {
		cond = cond_inverse(cond);
	} else if (!arg_is(op_cond(use), ARG_COND(IR_NE))) {
		return 0;
	}
	if (!cond || !unwritten_between(block, i, j, op_src(op)) ||
		!unwritten_between(block, i, j, op_src2(op))) {
		return 0;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_BRCOND, ARG_NUM(op_width(op)), *cond, *op_src(op),
					   *op_src2(op), *op_target(use)))) {
		return -1;
	}
	op_remove(block, i);
	return 1;
}

PASS_CHANGE_OPS(celio_compare_branch, "celio-compare-branch", "CELIO-02",
				rewrite, RESUME_SAME);
