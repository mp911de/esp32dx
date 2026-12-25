#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	if (!op_is(&block->op[at], IR_OP_INSN)) {
		return 0;
	}
	unsigned long end = block->next & 0xffff,
				  start = (unsigned long)op_insn_address(&block->op[at])->value;
	for (int i = at + 1; i < block->nop; i++) {
		if (op_is(&block->op[i], IR_OP_INSN)) {
			end = (unsigned long)op_insn_address(&block->op[i])->value;
			break;
		}
	}
	return (unsigned)((end - start) & 0xffff);
}

PASS_COUNT_OPS(qemu_insn_bytes, "qemu-insn-bytes", "QEMU-86", match);
