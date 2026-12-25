#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	uint64_t constant = 0;
	return op_is(op, IR_OP_LCALL16) && is_const(op_src(op), &constant) &&
		   is_const(op_src2(op), &constant);
}

PASS_COUNT_OPS(celio_far_call, "celio-far-call", "CELIO-32", match);
