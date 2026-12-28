#include "../pass.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	int length = 0;
	for (int j = 0; j < block->nop; j++) {
		if (op_is(&block->op[j], IR_OP_INSN)) {
			continue;
		}
		length = op_pure(&block->op[j]) ? length + 1 : 0;
		if (length == 2) {
			count++;
		}
	}
	return count;
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return sum_block_matches(ir, matches, match);
}

const PassInfo pass_ho_arith = {"ho-arith", "HO-02", PASS_REPORT, run};
