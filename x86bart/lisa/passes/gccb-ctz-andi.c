#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t zero = 0, mask = 0;
	if (!op_is(&block->op[j], IR_OP_CTZ) || op_width(&block->op[j]) != 32 ||
		!is_const(op_src2(&block->op[j]), &zero) || zero > 63) {
		return 0;
	}
	int k = find_fusion_partner(block, j);
	if (k < 0) {
		return 0;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	if (!op_is(second, IR_OP_AND) || op_width(second) != 32 ||
		!same_arg(op_src(second), op_dest(first))) {
		return 0;
	}
	if (!is_const(op_src2(second), &mask) || mask != 63) {
		return 0;
	}
	if (!op_replace(ir, block, k,
					OP(IR_OP_CTZ, ARG_NUM(32), *op_dest(second), *op_src(first),
					   *op_src2(first)))) {
		return -1;
	}
	op_remove(block, j);
	return 1;
}

PASS_CHANGE_OPS(gccb_ctz_andi, "gccb-ctz-andi", "GCCB-10", rewrite,
				RESUME_START);
