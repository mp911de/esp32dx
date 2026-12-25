#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return greedy_fusion(block, 0, true, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return count_blocks(ir, matches, match);
}

const PassInfo pass_ho_greedy = {"ho-greedy", "HO-06", PASS_REPORT, run};
