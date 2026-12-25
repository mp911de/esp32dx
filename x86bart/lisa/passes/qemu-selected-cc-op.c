#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_is(&block->op[at], IR_OP_MOVCOND) &&
		   arg_is(op_dest(&block->op[at]), ARG_REG(IR_CC_OP));
}

PASS_COUNT_OPS(qemu_selected_cc_op, "qemu-selected-cc-op", "QEMU-48", match);
