#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	int n = 0;
	if (!op_is(&block->op[j], IR_OP_INSN)) {
		return false;
	}
	for (int k = j + 1; k < block->nop && !op_is(&block->op[k], IR_OP_INSN);
		 k++) {
		n += op_real(&block->op[k]);
	}
	return n > 1;
}

PASS_COUNT_OPS(celio_multi_op_insns, "celio-multi-op-insns", "CELIO-11", match);
