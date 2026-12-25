#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_MOVCOND) && arg_is(op_dest(op), ARG_REG(IR_CC_OP));
}

PASS_COUNT_OPS(fog_shift_flags, "fog-shift-flags", "FOG-38", match);
