#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return greedy_fusion(block, 6, false, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return count_blocks(ir, matches, match);
}

const PassInfo pass_ho_length_6 = {"ho-length-6", "HO-13", PASS_REPORT, run};
