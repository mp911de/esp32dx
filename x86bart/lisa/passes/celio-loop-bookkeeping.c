#include <stdlib.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	uint64_t by = 0;
	return block_jumps_to_itself(block) && is_reg_step(block, j, &by);
}

PASS_COUNT_OPS(celio_loop_bookkeeping, "celio-loop-bookkeeping", "CELIO-64",
			   match);
