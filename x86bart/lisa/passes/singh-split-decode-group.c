#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned found = 0;
	int used = -1, count = 0, first = 0;
	for (int j = 0; j < block->nop; j++) {
		if (op_real(&block->op[j])) {
			first = count++ - 1;
		}
		if (!op_accesses_memory(&block->op[j])) {
			continue;
		}
		int k = find_prev_impure(block, j);
		if (k < 0 || k == used || block->op[k].code != block->op[j].code ||
			next_real(block, k) != j) {
			continue;
		}
		Place p = place(block, k), second = place(block, j);
		if (!(places_share_base(&p, &second) && place_span(&p, &second) <= 64 &&
			  first % 8 == 7)) {
			continue;
		}
		found++;
		used = j;
	}
	return found;
}

PASS_COUNT_BLOCKS(singh_split_decode_group, "singh-split-decode-group",
				  "SINGH-11", match);
