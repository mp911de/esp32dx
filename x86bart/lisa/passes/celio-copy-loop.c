#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_LOAD) || !block_jumps_to_itself(block)) {
		return false;
	}
	for (int k = j + 1; k < block->nop; k++) {
		if (op_is(&block->op[k], IR_OP_STORE) &&
			same_arg(op_store_value(&block->op[k]), op_dest(op))) {
			return true;
		}
		if (op_dest_is(&block->op[k], op_dest(op))) {
			return false;
		}
	}
	return false;
}

PASS_COUNT_OPS(celio_copy_loop, "celio-copy-loop", "CELIO-14", match);
