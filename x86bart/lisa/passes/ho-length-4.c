#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return greedy_fusion(block, 4, false, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return count_blocks(ir, matches, match);
}

const PassInfo pass_ho_length_4 = {"ho-length-4", "HO-11", PASS_REPORT, run};
