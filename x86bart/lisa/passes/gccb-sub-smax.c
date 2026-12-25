#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	uint64_t zero = 0;
	const IrOp* one = &block->op[j];
	if (!op_is(one, IR_OP_SUB) || !is_const(op_src(one), &zero) || zero) {
		return false;
	}
	int k = find_fusion_partner(block, j);
	return k >= 0 && op_width(&block->op[k]) == op_width(one) &&
		   is_max_select(&block->op[k], op_dest(one), op_src2(one));
}

PASS_COUNT_OPS(gccb_sub_smax, "gccb-sub-smax", "GCCB-11", match);
