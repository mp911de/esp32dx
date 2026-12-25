#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_BRCOND);
}

PASS_COUNT_OPS(celio_branch_count, "celio-branch-count", "CELIO-15", match);
