#include <string.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	int k = next_real(block, j);
	uint64_t constant = 0;
	if (k < 0 ||
		!(op_is(op, IR_OP_MOV) && arg_is(op_dest(op), ARG_REG(IR_EIP)) &&
		  is_const(op_src(op), &constant))) {
		return false;
	}
	return op_is(&block->op[k], IR_OP_JUMP) && straight_between(block, j, k);
}

PASS_COUNT_OPS(singh_far_jump, "singh-far-jump", "SINGH-23", match);
