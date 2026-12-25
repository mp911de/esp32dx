#include "../pass.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		int64_t x = 0, y = 0;
		int k = op_accesses_memory(&block->op[j])
					? find_next_same_op(block, j, false)
					: -1;
		if (k < 0 || !is_word_pair(&block->op[j], &block->op[k]) ||
			!same_base(block, j, k, &x, &y)) {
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

PASS_COUNT_BLOCKS(gccb_ldst_pair_dec, "gccb-ldst-pair-dec", "GCCB-03", match);
