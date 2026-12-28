#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	int used = -1;
	for (int j = 0; j < block->nop; j++) {
		if (!op_is(&block->op[j], IR_OP_STORE)) {
			continue;
		}
		bool between = false;
		for (int k = j - 1; k > used && (op_accesses_memory(&block->op[k]) ||
										 op_pure(&block->op[k]) ||
										 op_is(&block->op[k], IR_OP_INSN));
			 k--) {
			if (!op_is(&block->op[k], IR_OP_STORE)) {
				continue;
			}
			if (!same_ops_within_64_bytes(block, k, j)) {
				between = true;
				continue;
			}
			if (between) {
				count++;
				used = j;
			}
			break;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_blocked_store_coalescing,
				  "singh-blocked-store-coalescing", "SINGH-79", match);
