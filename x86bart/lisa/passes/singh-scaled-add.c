#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	int k = next_real(block, j);
	uint64_t constant = 0;
	if (k < 0 || !(op_is(op, IR_OP_SHL) && is_const(op_src2(op), &constant) &&
				   constant >= 1 && constant <= 3)) {
		return false;
	}
	return op_is(&block->op[k], IR_OP_ADD) &&
		   is_only_use_on_straight_path(block, j, k);
}

PASS_COUNT_OPS(singh_scaled_add, "singh-scaled-add", "SINGH-18", match);
