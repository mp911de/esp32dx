#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t m = 0;
	if (!mask_of(&block->op[j], &m)) {
		return 0;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0) {
		return 0;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	if (!op_is(second, IR_OP_MOV) || op_width(second) != w) {
		return 0;
	}
	bool ok = op_is(first, IR_OP_ZEXT8)
				  ? op_replace(ir, block, k,
							   OP(IR_OP_ZEXT8, ARG_NUM(w), *op_dest(second),
								  *op_src(first)))
				  : op_replace(ir, block, k,
							   OP(IR_OP_AND, ARG_NUM(w), *op_dest(second),
								  *op_src(first), *op_src2(first)));
	if (!ok) {
		return -1;
	}
	op_remove(block, j);
	return 1;
}

PASS_CHANGE_OPS(gccb_andi_add, "gccb-andi-add", "GCCB-15", rewrite,
				RESUME_START);
