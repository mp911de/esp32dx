#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_ADD) || is_immediate(op_src(op)) ||
		is_immediate(op_src2(op))) {
		return false;
	}
	int use = find_only_reader(block, j);
	return use >= 0 && op_is(&block->op[use], IR_OP_LOAD);
}

PASS_COUNT_OPS(celio_indexed_load, "celio-indexed-load", "CELIO-23", match);
