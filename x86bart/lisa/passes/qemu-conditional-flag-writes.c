#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_MOVCOND) ||
		!same_arg(op_dest(op), op_false_value(op))) {
		return false;
	}
	return arg_is(op_dest(op), ARG_REG(IR_CC_DST)) ||
		   arg_is(op_dest(op), ARG_REG(IR_CC_SRC));
}

PASS_COUNT_OPS(qemu_conditional_flag_writes, "qemu-conditional-flag-writes",
			   "QEMU-47", match);
