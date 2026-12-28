#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t left = 0, right = 0;
	if (!op_is(&block->op[j], IR_OP_SHL) ||
		!is_const(op_src2(&block->op[j]), &left)) {
		return CHANGE_NONE;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0) {
		return CHANGE_NONE;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	bool arithmetic = op_is(second, IR_OP_SAR);
	if ((!arithmetic && !op_is(second, IR_OP_SHR)) || w != 32 ||
		op_width(second) != w) {
		return CHANGE_NONE;
	}
	if (!same_arg(op_src(second), op_dest(first)) ||
		!is_const(op_src2(second), &right) || right >= 32 || left > right) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, k,
					OP(arithmetic ? IR_OP_SEXTRACT : IR_OP_EXTRACT, ARG_NUM(32),
					   *op_dest(second), *op_src(first), ARG_NUM(right - left),
					   ARG_NUM(32 - right)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_bfext, "gcc-bfext", "GCC-20", rewrite, RESUME_START);
