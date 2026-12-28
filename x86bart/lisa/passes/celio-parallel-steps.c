#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	uint64_t by = 0, other = 0;
	if (!block_jumps_to_itself(block) || !is_reg_step(block, j, &by)) {
		return false;
	}
	for (int k = 0; k < j; k++) {
		if (is_reg_step(block, k, &other) && other == by &&
			op_is(&block->op[k], block->op[j].code) &&
			!same_arg(op_src(&block->op[k]), op_src(&block->op[j]))) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(celio_parallel_steps, "celio-parallel-steps", "CELIO-74", match);
