#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_LOAD)) {
		return false;
	}
	int k = find_prev_impure(block, j);
	return k >= 0 && op_is(&block->op[k], IR_OP_LOAD) &&
		   result_feeds_address(block, k, j);
}

PASS_COUNT_OPS(singh_deadlock, "singh-deadlock", "SINGH-57", match);
