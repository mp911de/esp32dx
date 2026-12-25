#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	(void)ir;
	const IrOp* op = &block->op[at];
	const IrArg* dest = op_dest(op);
	if (!dest || !is_temp(dest) ||
		(!op_pure(op) && !op_is(op, IR_OP_FLAGS_ALL) &&
		 !op_is(op, IR_OP_FLAGS_C))) {
		return 0;
	}
	if (count_reads(block, dest, 0, block->nop)) {
		return 0;
	}
	op_remove(block, at);
	return 1;
}

PASS_CHANGE_OPS(qemu_dead_source_temp, "qemu-dead-source-temp", "QEMU-06",
				rewrite, RESUME_START);
