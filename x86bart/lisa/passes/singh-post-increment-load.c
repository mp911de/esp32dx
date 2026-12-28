#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		if (!op_is(&block->op[j], IR_OP_LOAD)) {
			continue;
		}
		Place p = place(block, j);
		bool hit = false;
		for (int k = j + 1;
			 !hit && k < block->nop &&
			 (op_pure(&block->op[k]) || op_is(&block->op[k], IR_OP_INSN));
			 k++) {
			for (int t = 0; t < p.n && t < PLACE_TERMS; t++) {
				hit |= is_reg(p.term[t].value) &&
					   is_pointer_step(block, k, p.term[t].value);
			}
		}
		if (hit) {
			count++;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_post_increment_load, "singh-post-increment-load",
				  "SINGH-17", match);
