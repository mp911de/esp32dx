#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	int used = -1;
	for (int j = 0; j < block->nop; j++) {
		if (!op_accesses_memory(&block->op[j])) {
			continue;
		}
		int k = find_prev_impure(block, j);
		if (k < 0 || k == used || block->op[k].code != block->op[j].code ||
			next_real(block, k) != j) {
			continue;
		}
		Place first = place(block, k), second = place(block, j);
		if (!(places_share_base(&first, &second) &&
			  first.bytes == second.bytes &&
			  places_adjacent(&first, &second))) {
			continue;
		}
		count++;
		used = j;
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_architectural_pair, "singh-architectural-pair",
				  "SINGH-31", match);
