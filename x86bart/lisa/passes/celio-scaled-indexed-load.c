#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	uint64_t constant = 0;
	if (!op_is(op, IR_OP_SHL) || !is_const(op_src2(op), &constant) ||
		constant < 1 || constant > 3) {
		return false;
	}
	int sum = find_only_reader(block, j);
	if (sum < 0 || !op_is(&block->op[sum], IR_OP_ADD)) {
		return false;
	}
	int use = find_only_reader(block, sum);
	return use >= 0 && op_is(&block->op[use], IR_OP_LOAD);
}

PASS_COUNT_OPS(celio_scaled_indexed_load, "celio-scaled-indexed-load",
			   "CELIO-24", match);
