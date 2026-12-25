#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (op_is(op, IR_OP_MOV)) {
		return arg_is(op_dest(op), ARG_REG(IR_CC_OP)) &&
			   equals(op_src(op), CC_OP_ADCOX);
	}
	return op_is(op, IR_OP_MOVCOND) && arg_is(op_dest(op), ARG_REG(IR_CC_OP)) &&
		   (equals(op_true_value(op), CC_OP_ADCOX) ||
			equals(op_false_value(op), CC_OP_ADCOX));
}

PASS_COUNT_OPS(qemu_split_carry_overflow, "qemu-split-carry-overflow",
			   "QEMU-51", match);
