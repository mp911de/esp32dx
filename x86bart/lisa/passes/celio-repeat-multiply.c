#include <string.h>

#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	const IrArg* dest = op_dest(op);
	if (!op_is(op, IR_OP_MUL) || !is_temp(dest) || same_arg(dest, op_src(op)) ||
		same_arg(dest, op_src2(op))) {
		return CHANGE_NONE;
	}
	for (int j = i + 1; j < block->nop && straight_between(block, i, j); j++) {
		const IrOp* use = &block->op[j];
		if (!op_is(use, IR_OP_MUL) || op_width(use) != op_width(op) ||
			same_arg(op_dest(use), dest)) {
			continue;
		}
		bool equal = same_arg(op_src(use), op_src(op)) &&
					 same_arg(op_src2(use), op_src2(op));
		bool turned = same_arg(op_src(use), op_src2(op)) &&
					  same_arg(op_src2(use), op_src(op));
		if (!equal && !turned) {
			continue;
		}
		if (!unwritten_between(block, i, j, op_src(op)) ||
			!unwritten_between(block, i, j, op_src2(op)) ||
			!unwritten_between(block, i, j, dest)) {
			return CHANGE_NONE;
		}
		return op_replace(
				   ir, block, j,
				   OP(IR_OP_MOV, ARG_NUM(op_width(op)), *op_dest(use), *dest))
				   ? CHANGE_DONE
				   : CHANGE_FAILED;
	}
	return CHANGE_NONE;
}

PASS_CHANGE_OPS(celio_repeat_multiply, "celio-repeat-multiply", "CELIO-41",
				rewrite, RESUME_SAME);
