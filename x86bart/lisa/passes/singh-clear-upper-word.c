#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* first = &block->op[j];
	uint64_t left = 0, right = 0;
	int k = next_real(block, j);
	if (k < 0 || !op_is(first, IR_OP_SHL) || op_width(first) != 64 ||
		!is_const(op_src2(first), &left) || left != 32) {
		return 0;
	}
	const IrOp* second = &block->op[k];
	if (!op_is(second, IR_OP_SHR) || op_width(second) != 64 ||
		!is_const(op_src2(second), &right) || right < 29 || right > 32) {
		return 0;
	}
	if (!same_arg(op_src(second), op_dest(first)) ||
		!is_single_use(block, j, k)) {
		return 0;
	}
	bool done =
		right == 32
			? op_replace(ir, block, k,
						 OP(IR_OP_ZEXT32, ARG_NUM(64), *op_dest(second),
							*op_src(first)))
			: op_replace(ir, block, k,
						 OP(IR_OP_DEPOSIT, ARG_NUM(64), *op_dest(second),
							ARG_WIDE(0x0), *op_src(first),
							ARG_NUM((int)(32 - right)), ARG_NUM(32)));
	if (!done) {
		return -1;
	}
	op_remove(block, j);
	return 1;
}

PASS_CHANGE_OPS(singh_clear_upper_word, "singh-clear-upper-word", "SINGH-19",
				rewrite, RESUME_SAME);
