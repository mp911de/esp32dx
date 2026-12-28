#include "../pass.h"

static unsigned match(const IrBlock* block) {
	return count_greedy_fusions(block, 2, false, false);
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return sum_block_matches(ir, matches, match);
}

const PassInfo pass_ho_length_2 = {"ho-length-2", "HO-09", PASS_REPORT, run};
