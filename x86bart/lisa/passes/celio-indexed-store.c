#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_ADD) || is_immediate(op_src(op)) ||
		is_immediate(op_src2(op))) {
		return false;
	}
	int use = find_only_reader(block, j);
	return use >= 0 && op_is(&block->op[use], IR_OP_STORE) &&
		   same_arg(op_addr(&block->op[use]), op_dest(op)) &&
		   !same_arg(op_store_value(&block->op[use]), op_dest(op));
}

PASS_COUNT_OPS(celio_indexed_store, "celio-indexed-store", "CELIO-19", match);
