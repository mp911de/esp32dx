#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_is(&block->op[at], IR_OP_FLAGS_C) &&
		   arg_is(op_dest(&block->op[at]), ARG_REG(IR_CC_SRC));
}

PASS_COUNT_OPS(qemu_saved_carries, "qemu-saved-carries", "QEMU-46", match);
