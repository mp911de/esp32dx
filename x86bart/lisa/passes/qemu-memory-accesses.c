#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_accesses_memory(&block->op[at]);
}

PASS_COUNT_OPS(qemu_memory_accesses, "qemu-memory-accesses", "QEMU-88", match);
