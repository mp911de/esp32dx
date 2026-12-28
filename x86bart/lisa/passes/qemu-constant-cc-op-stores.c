#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	return op_is(op, IR_OP_MOV) && arg_is(op_dest(op), ARG_REG(IR_CC_OP)) &&
		   is_const(op_src(op), &cc_op);
}

PASS_COUNT_OPS(qemu_constant_cc_op_stores, "qemu-constant-cc-op-stores",
			   "QEMU-08", match);
