#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return greedy_fusion(block, 8, false, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return count_blocks(ir, matches, match);
}

const PassInfo pass_ho_length_8 = {"ho-length-8", "HO-15", PASS_REPORT, run};
