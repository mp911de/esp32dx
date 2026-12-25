#include <stdlib.h>

#include "../pass.h"

static bool is_store_pair(const IrOp* first, const IrOp* second) {
	return op_is(first, IR_OP_STORE) &&
		   same_arg(op_size_arg(first), op_size_arg(second));
}

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		int64_t x = 0, y = 0;
		int k = op_accesses_memory(&block->op[j])
					? find_next_same_op(block, j, false)
					: -1;
		if (k < 0 || !is_store_pair(&block->op[j], &block->op[k]) ||
			!same_base(block, j, k, &x, &y)) {
			continue;
		}
		int64_t bytes = op_bytes(&block->op[j]), low = x < y ? x : y,
				high = x < y ? y : x;
		if (high - low != bytes || low % (2 * bytes)) {
			continue;
		}
		count++;
		j = k;
	}
	return count;
}

PASS_COUNT_BLOCKS(gccb_aligned_std, "gccb-aligned-std", "GCCB-01", match);
