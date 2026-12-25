#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_is(&block->op[at], IR_OP_JUMP);
}

PASS_COUNT_OPS(qemu_direct_jumps, "qemu-direct-jumps", "QEMU-71", match);
