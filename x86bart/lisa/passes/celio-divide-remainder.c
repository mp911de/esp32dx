#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_DIV) || op_is(&block->op[j], IR_OP_IDIV);
}

PASS_COUNT_OPS(celio_divide_remainder, "celio-divide-remainder", "CELIO-42",
			   match);
