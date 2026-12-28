#include "../pass.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		int64_t x = 0, y = 0;
		int k = op_accesses_memory(&block->op[j])
					? find_next_same_op(block, j, false)
					: -1;
		if (k < 0 || !is_access32_pair(&block->op[j], &block->op[k]) ||
			!get_offsets_from_shared_base(block, j, k, &x, &y)) {
			continue;
		}
		if (x - y != 4 || y % 4) {
			continue;
		}
		count++;
		j = k;
	}
	return count;
}

PASS_COUNT_BLOCKS(gcc_ldst_pair_dec, "gcc-ldst-pair-dec", "GCC-17", match);
