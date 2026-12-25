#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		if (!op_accesses_memory(&block->op[j])) {
			continue;
		}
		bool hit = false;
		for (int k = j - 1;
			 !hit && k >= 0 &&
			 (op_pure(&block->op[k]) || op_is(&block->op[k], IR_OP_INSN));
			 k--) {
			const IrArg* dest = op_dest(&block->op[k]);
			hit = dest && is_reg(dest) && is_pointer_step(block, k, dest) &&
				  result_feeds_address(block, k, j);
		}
		if (hit) {
			count++;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_pre_increment, "singh-pre-increment", "SINGH-28",
				  match);
