#include <string.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_LOAD)) {
		return false;
	}
	int k = next_real(block, j);
	if (k < 0 || !straight_between(block, j, k) ||
		!op_is(&block->op[k], IR_OP_LOAD)) {
		return false;
	}
	return same_arg(op_dest(&block->op[j]), op_addr(&block->op[k]));
}

PASS_COUNT_OPS(singh_dependent_loads, "singh-dependent-loads", "SINGH-14",
			   match);
