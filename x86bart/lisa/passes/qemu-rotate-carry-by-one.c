#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	return (op_is(op, IR_OP_RCL) || op_is(op, IR_OP_RCR)) &&
		   equals(op_src2(op), 1);
}

PASS_COUNT_OPS(qemu_rotate_carry_by_one, "qemu-rotate-carry-by-one", "QEMU-53",
			   match);
