#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_MOVCOND);
}

PASS_COUNT_OPS(celio_software_conditional_move,
			   "celio-software-conditional-move", "CELIO-56", match);
