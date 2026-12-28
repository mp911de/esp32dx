#include <stdlib.h>
#include <string.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block, int j) {
	int step = 0;
	return op_is(&block->op[j], IR_OP_STORE) &&
		   find_adjacent_next_access(block, j, &step) >= 0;
}

PASS_COUNT_OPS(celio_store_pair, "celio-store-pair", "CELIO-44", match);
