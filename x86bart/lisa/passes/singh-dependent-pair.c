#include "../pass.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		int k = next_real(block, j);
		if (k < 0 || !op_pure(&block->op[j]) || !op_pure(&block->op[k]) ||
			!is_only_use_on_straight_path(block, j, k)) {
			continue;
		}
		count++;
		j = k;
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_dependent_pair, "singh-dependent-pair", "SINGH-80",
				  match);
