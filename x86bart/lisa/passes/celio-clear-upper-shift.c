#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	uint64_t left = 0, right = 0;
	if (!op_is(op, IR_OP_SHL) || !is_const(op_src2(op), &left)) {
		return CHANGE_NONE;
	}
	int j = find_only_reader(block, i), w = op_width(op);
	if (j < 0 || left >= (uint64_t)w) {
		return CHANGE_NONE;
	}
	const IrOp* use = &block->op[j];
	if (!op_is(use, IR_OP_SHR) || op_width(use) != w ||
		!same_arg(op_src(use), op_dest(op)) ||
		!is_const(op_src2(use), &right)) {
		return CHANGE_NONE;
	}
	if (!right || right >= left || left - right > 3 ||
		!unwritten_between(block, i, j, op_src(op))) {
		return CHANGE_NONE;
	}
	const IrArg zero = w == 64 ? ARG_WIDE(0) : ARG_CONST(0);
	int shift = (int)(left - right);
	if (!op_replace(ir, block, j,
					OP(IR_OP_DEPOSIT, ARG_NUM(w), *op_dest(use), zero,
					   *op_src(op), ARG_NUM(shift), ARG_NUM(w - (int)left)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, i);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(celio_clear_upper_shift, "celio-clear-upper-shift", "CELIO-26",
				rewrite, RESUME_SAME);
