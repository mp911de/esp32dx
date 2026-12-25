#include "../pass.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	int ops = 0;
	for (int j = 0; j < block->nop; j++) {
		if (op_is(&block->op[j], IR_OP_INSN)) {
			ops = 0;
		} else if (op_real(&block->op[j]) && ++ops == 2) {
			count++;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_cracked, "singh-cracked", "SINGH-01", match);
