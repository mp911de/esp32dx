#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_is(&block->op[at], IR_OP_LEAVE);
}

PASS_COUNT_OPS(qemu_indirect_exits, "qemu-indirect-exits", "QEMU-72", match);
