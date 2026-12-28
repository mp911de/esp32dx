#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	(void)ir;
	const IrOp* op = &block->op[at];
	const IrArg* dest = op_dest(op);
	if (!dest || !is_temp(dest) ||
		(!op_pure(op) && !op_is(op, IR_OP_FLAGS_ALL) &&
		 !op_is(op, IR_OP_FLAGS_C))) {
		return CHANGE_NONE;
	}
	if (count_readers(block, dest, 0, block->nop)) {
		return CHANGE_NONE;
	}
	op_remove(block, at);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(qemu_unread_temp, "qemu-unread-temp", "QEMU-06", rewrite,
				RESUME_START);
