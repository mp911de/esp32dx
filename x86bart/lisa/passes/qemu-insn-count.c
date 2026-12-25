#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	return op_is(&block->op[at], IR_OP_INSN);
}

PASS_COUNT_OPS(qemu_insn_count, "qemu-insn-count", "QEMU-85", match);
