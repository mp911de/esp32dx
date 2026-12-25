#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	uint64_t constant = 0;
	if (!op_is(op, IR_OP_SHL) || !is_const(op_src2(op), &constant) ||
		constant < 1 || constant > 3) {
		return false;
	}
	int use = find_only_reader(block, j);
	return use >= 0 && op_is(&block->op[use], IR_OP_ADD);
}

PASS_COUNT_OPS(celio_load_effective_address, "celio-load-effective-address",
			   "CELIO-22", match);
