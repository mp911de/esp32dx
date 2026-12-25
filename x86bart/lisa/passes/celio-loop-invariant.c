#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	bool read = false;
	if (!block_jumps_to_itself(block) ||
		!(op_pure(op) ||
		  (op_is(op, IR_OP_LOAD) && !block_has_op(block, IR_OP_STORE)))) {
		return false;
	}
	for (int n = 0; op_input(op, n); n++) {
		if (is_immediate(op_input(op, n))) {
			continue;
		}
		if (!unwritten_between(block, -1, block->nop, op_input(op, n))) {
			return false;
		}
		read = true;
	}
	return read;
}

PASS_COUNT_OPS(celio_loop_invariant, "celio-loop-invariant", "CELIO-55", match);
