#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_ZEXT8) && !op_is(op, IR_OP_ZEXT16) &&
		!op_is(op, IR_OP_ZEXT32)) {
		return false;
	}
	int sum = find_only_reader(block, j);
	if (sum < 0 || !op_is(&block->op[sum], IR_OP_ADD)) {
		return false;
	}
	int use = find_only_reader(block, sum);
	if (use < 0) {
		return false;
	}
	return op_is(&block->op[use], IR_OP_LOAD) ||
		   (op_is(&block->op[use], IR_OP_STORE) &&
			same_arg(op_addr(&block->op[use]), op_dest(&block->op[sum])));
}

PASS_COUNT_OPS(celio_zero_extended_index, "celio-zero-extended-index",
			   "CELIO-27", match);
