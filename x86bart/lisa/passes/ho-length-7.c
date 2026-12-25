#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return greedy_fusion(block, 7, false, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return count_blocks(ir, matches, match);
}

const PassInfo pass_ho_length_7 = {"ho-length-7", "HO-14", PASS_REPORT, run};
