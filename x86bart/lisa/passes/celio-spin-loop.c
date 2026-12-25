#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_JUMP) &&
		   (unsigned long)op_target(&block->op[j])->value == block->key &&
		   block_has_op(block, IR_OP_LOAD) &&
		   block_has_op(block, IR_OP_BRCOND) &&
		   !block_has_op(block, IR_OP_STORE) &&
		   !block_has_op(block, IR_OP_SETENV);
}

PASS_COUNT_OPS(celio_spin_loop, "celio-spin-loop", "CELIO-75", match);
