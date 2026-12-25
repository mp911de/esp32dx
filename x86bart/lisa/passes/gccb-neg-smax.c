#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* one = &block->op[j];
	if (!op_is(one, IR_OP_NEG)) {
		return false;
	}
	int k = find_fusion_partner(block, j);
	return k >= 0 && op_width(&block->op[k]) == op_width(one) &&
		   is_max_select(&block->op[k], op_dest(one), op_src(one));
}

PASS_COUNT_OPS(gccb_neg_smax, "gccb-neg-smax", "GCCB-12", match);
