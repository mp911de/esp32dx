#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_INSN)) {
		return false;
	}
	unsigned long at = (unsigned long)op_insn_address(&block->op[j])->value,
				  next = block->next & 0xffff;
	for (int k = j + 1; k < block->nop; k++) {
		if (op_is(&block->op[k], IR_OP_INSN)) {
			next = (unsigned long)op_insn_address(&block->op[k])->value;
			break;
		}
	}
	return ((next - at) & 0xffff) > 4;
}

PASS_COUNT_OPS(celio_guest_bytes, "celio-guest-bytes", "CELIO-07", match);
