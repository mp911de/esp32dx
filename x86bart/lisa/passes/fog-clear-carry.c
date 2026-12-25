#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_AND) && arg_is(op_dest(op), ARG_REG(IR_CC_SRC)) &&
		   arg_is(op_src(op), ARG_REG(IR_CC_SRC)) &&
		   arg_is(op_src2(op), ARG_CONST(0xfffffffe));
}

PASS_COUNT_OPS(fog_clear_carry, "fog-clear-carry", "FOG-32", match);
