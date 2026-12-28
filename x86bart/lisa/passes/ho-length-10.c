#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return count_greedy_fusions(block, 10, false, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return sum_block_matches(ir, matches, match);
}

const PassInfo pass_ho_length_10 = {"ho-length-10", "HO-17", PASS_REPORT, run};
