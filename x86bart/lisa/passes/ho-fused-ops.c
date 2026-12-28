#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return count_greedy_fusions(block, 0, false, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return sum_block_matches(ir, matches, match);
}

const PassInfo pass_ho_fused_ops = {"ho-fused-ops", "HO-08", PASS_REPORT, run};
