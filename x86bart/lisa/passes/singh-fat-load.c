#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	Place line = {0};
	bool valid = false;
	for (int j = 0; j < block->nop; j++) {
		const IrOp* op = &block->op[j];
		if (!op_is(op, IR_OP_LOAD)) {
			if (!op_pure(op) && !op_is(op, IR_OP_INSN)) {
				valid = false;
			}
			continue;
		}
		Place access = place(block, j);
		if (valid && places_share_base(&line, &access) &&
			line.off / 64 == access.off / 64) {
			count++;
		}
		line = access;
		valid = true;
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_fat_load, "singh-fat-load", "SINGH-76", match);
