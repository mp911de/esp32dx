#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_is(&block->op[at], IR_OP_READ_EFLAGS);
}

PASS_COUNT_OPS(qemu_eflags_reads, "qemu-eflags-reads", "QEMU-66", match);
