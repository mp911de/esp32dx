#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_LOAD)) {
		return false;
	}
	int use = find_only_reader(block, j);
	return use >= 0 && (op_is(&block->op[use], IR_OP_BRCOND) ||
						op_is(&block->op[use], IR_OP_SETCOND));
}

PASS_COUNT_OPS(celio_load_compare, "celio-load-compare", "CELIO-67", match);
