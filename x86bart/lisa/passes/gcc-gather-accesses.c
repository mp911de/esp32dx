#include <stdlib.h>

#include "../pass.h"

static bool is_matching_access_pair(const IrOp* first, const IrOp* second) {
	if (!same_arg(op_size_arg(first), op_size_arg(second))) {
		return false;
	}
	return op_is(first, IR_OP_STORE) ||
		   (is_access32(first) &&
			same_arg(op_width_arg(first), op_width_arg(second)));
}

static int rewrite(Ir* ir, IrBlock* block) {
	(void)ir;
	int count = 0;
	for (int j = 0; j < block->nop; j++) {
		int64_t x = 0, y = 0;
		int k = op_accesses_memory(&block->op[j])
					? find_next_same_op(block, j, true)
					: -1;
		if (k < 0 || !is_matching_access_pair(&block->op[j], &block->op[k]) ||
			!get_offsets_from_shared_base(block, j, k, &x, &y)) {
			continue;
		}
		int64_t bytes = op_bytes(&block->op[j]);
		if (x % bytes || (y - x != bytes && x - y != bytes)) {
			continue;
		}
		if (next_real(block, j) != k) {
			int at = j;
			for (int n = j + 1; n < k; n++) {
				if (op_real(&block->op[n])) {
					op_move(block, n, at++);
				}
			}
			count++;
		}
		j = k;
	}
	return count;
}

PASS_CHANGE_BLOCKS(gcc_gather_accesses, "gcc-gather-accesses", "GCC-36",
				   rewrite);
