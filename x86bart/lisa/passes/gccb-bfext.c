#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t left = 0, right = 0;
	if (!op_is(&block->op[j], IR_OP_SHL) ||
		!is_const(op_src2(&block->op[j]), &left)) {
		return 0;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0) {
		return 0;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	bool arithmetic = op_is(second, IR_OP_SAR);
	if ((!arithmetic && !op_is(second, IR_OP_SHR)) || w != 32 ||
		op_width(second) != w) {
		return 0;
	}
	if (!same_arg(op_src(second), op_dest(first)) ||
		!is_const(op_src2(second), &right) || right >= 32 || left > right) {
		return 0;
	}
	if (!op_replace(ir, block, k,
					OP(arithmetic ? IR_OP_SEXTRACT : IR_OP_EXTRACT, ARG_NUM(32),
					   *op_dest(second), *op_src(first), ARG_NUM(right - left),
					   ARG_NUM(32 - right)))) {
		return -1;
	}
	op_remove(block, j);
	return 1;
}

PASS_CHANGE_OPS(gccb_bfext, "gccb-bfext", "GCCB-06", rewrite, RESUME_START);
