#include <stdlib.h>

#include "../pass.h"

static bool is_sortable_pair(const IrOp* first, const IrOp* second) {
	if (!same_arg(op_size_arg(first), op_size_arg(second))) {
		return false;
	}
	return op_is(first, IR_OP_STORE) ||
		   (is_word_access(first) &&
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
		if (k < 0 || !is_sortable_pair(&block->op[j], &block->op[k]) ||
			!same_base(block, j, k, &x, &y)) {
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

PASS_CHANGE_BLOCKS(gccb_mem_sort, "gccb-mem-sort", "GCCB-22", rewrite);
