#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return greedy_fusion(block, 2, false, true);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return count_blocks(ir, matches, match);
}

const PassInfo pass_ho_independent_pairs = {"ho-independent-pairs", "HO-19",
											PASS_REPORT, run};
