#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_DIV) || op_is(&block->op[j], IR_OP_IDIV);
}

PASS_COUNT_OPS(singh_divides, "singh-divides", "SINGH-25", match);
