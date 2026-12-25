#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_is(&block->op[at], IR_OP_SETENV) &&
		   arg_is(op_field(&block->op[at]), ARG_FIELD(IR_IGNORED));
}

PASS_COUNT_OPS(qemu_hidden_flag_updates, "qemu-hidden-flag-updates", "QEMU-73",
			   match);
