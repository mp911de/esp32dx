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
		if (k < 0 || k == used || block->op[k].code != block->op[j].code) {
			continue;
		}
		Place first = place(block, k), second = place(block, j);
		if (!(places_share_base(&first, &second) &&
			  place_span(&first, &second) <= 64 &&
			  (first.n ||
			   first.off / 64 != (first.off + first.bytes - 1) / 64 ||
			   first.off / 64 != second.off / 64 ||
			   second.off / 64 != (second.off + second.bytes - 1) / 64))) {
			continue;
		}
		count++;
		used = j;
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_possible_line_crossers, "singh-possible-line-crossers",
				  "SINGH-12", match);
