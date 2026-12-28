#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_MOVCOND);
}

PASS_COUNT_OPS(celio_movcond_count, "celio-movcond-count", "CELIO-56", match);
