#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_JUMP)) {
		return false;
	}
	unsigned long to = (unsigned long)op_target(&block->op[j])->value;
	return to >> 16 == block->key >> 16 && to <= block->key;
}

PASS_COUNT_OPS(celio_backward_jumps, "celio-backward-jumps", "CELIO-34", match);
