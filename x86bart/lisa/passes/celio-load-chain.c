#include "../pass.h"

static bool value_comes_from_load(const IrBlock* block, int at,
								  const IrArg* value, int depth) {
	if (!depth || is_immediate(value)) {
		return false;
	}
	int k = find_writer_since_label(block, at, value);
	if (k < 0) {
		return false;
	}
	const IrOp* op = &block->op[k];
	if (op_is(op, IR_OP_LOAD)) {
		return true;
	}
	if (!op_pure(op)) {
		return false;
	}
	for (int n = 0; op_input(op, n); n++) {
		if (value_comes_from_load(block, k, op_input(op, n), depth - 1)) {
			return true;
		}
	}
	return false;
}

static unsigned match(const IrBlock* block, int j) {
	return op_is(&block->op[j], IR_OP_LOAD) &&
		   value_comes_from_load(block, j, op_addr(&block->op[j]), 8);
}

PASS_COUNT_OPS(celio_load_chain, "celio-load-chain", "CELIO-54", match);
