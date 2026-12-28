#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	int last = -1;
	for (int j = 0; j < block->nop; j++) {
		int at[4] = {-1, -1, -1, j};
		for (int k = 2; k >= 0 && at[k + 1] >= 0; k--) {
			at[k] = find_prev_impure(block, at[k + 1]);
		}
		bool loads = at[0] > last;
		for (int k = 0; k < 4 && loads; k++) {
			loads = op_is(&block->op[at[k]], IR_OP_LOAD);
		}
		if (!loads || same_ops_within_64_bytes(block, at[0], at[1])) {
			continue;
		}
		bool crossed = same_ops_within_64_bytes(block, at[0], at[2]) &&
					   same_ops_within_64_bytes(block, at[1], at[3]);
		bool nested = same_ops_within_64_bytes(block, at[0], at[3]) &&
					  same_ops_within_64_bytes(block, at[1], at[2]);
		if (!crossed && !nested) {
			continue;
		}
		count++;
		last = j;
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_nested_pairs, "singh-nested-pairs", "SINGH-53", match);
