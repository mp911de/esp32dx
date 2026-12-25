#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	uint64_t constant = 0;
	const IrOp* op = &block->op[j];
	int k = next_real(block, j);
	if (k < 0 ||
		!(op_is(op, IR_OP_ADD) && arg_is(op_src(op), ARG_REG(IR_CS_BASE)) &&
		  is_const(op_src2(op), &constant))) {
		return false;
	}
	return op_is(&block->op[k], IR_OP_LOAD) && is_single_use(block, j, k);
}

PASS_COUNT_OPS(singh_pc_relative_load, "singh-pc-relative-load", "SINGH-26",
			   match);
