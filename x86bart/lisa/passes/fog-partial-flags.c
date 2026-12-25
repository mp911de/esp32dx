#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return (op_is(op, IR_OP_SETCOND) || op_is(op, IR_OP_FLAGS_C)) &&
		   arg_is(op_dest(op), ARG_REG(IR_CC_SRC));
}

PASS_COUNT_OPS(fog_partial_flags, "fog-partial-flags", "FOG-37", match);
