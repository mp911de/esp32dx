#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	if (!op_is(&block->op[at], IR_OP_INSN)) {
		return false;
	}
	for (int i = at + 1; i < block->nop && !op_is(&block->op[i], IR_OP_INSN);
		 i++) {
		if (op_accesses_memory(&block->op[i])) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(qemu_memory_insns, "qemu-memory-insns", "QEMU-94", match);
