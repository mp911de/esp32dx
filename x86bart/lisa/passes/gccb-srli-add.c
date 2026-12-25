#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	uint64_t count = 0;
	const IrOp* first = &block->op[j];
	if (!op_is(first, IR_OP_SHR) || !is_const(op_src2(first), &count) ||
		count > 3) {
		return false;
	}
	int k = find_fusion_partner(block, j);
	if (k < 0) {
		return false;
	}
	const IrOp* second = &block->op[k];
	if (!op_is(second, IR_OP_ADD) || op_width(second) != op_width(first) ||
		!same_arg(op_src(second), op_dest(first))) {
		return false;
	}
	return is_temp_or_reg(op_src2(second));
}

PASS_COUNT_OPS(gccb_srli_add, "gccb-srli-add", "GCCB-08", match);
