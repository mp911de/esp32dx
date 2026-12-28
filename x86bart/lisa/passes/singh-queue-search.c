#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	bool* used = calloc((size_t)block->nop + 1, sizeof *used);
	if (!used) {
		abort();
	}
	for (int j = 0; j < block->nop; j++) {
		if (!op_accesses_memory(&block->op[j])) {
			continue;
		}
		for (int k = j - 1, seen = 0;
			 k >= 0 && seen < 139 && !op_is(&block->op[k], IR_OP_LABEL); k--) {
			seen += op_real(&block->op[k]);
			if (used[k] || !op_accesses_memory(&block->op[k]) ||
				!same_ops_within_64_bytes(block, k, j)) {
				continue;
			}
			used[k] = used[j] = true;
			count++;
			break;
		}
	}
	free(used);
	return count;
}

PASS_COUNT_BLOCKS(singh_queue_search, "singh-queue-search", "SINGH-40", match);
