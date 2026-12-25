#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_STORE) && block_jumps_to_itself(block) &&
		   !block_has_op(block, IR_OP_LOAD);
}

PASS_COUNT_OPS(celio_fill_loop, "celio-fill-loop", "CELIO-13", match);
