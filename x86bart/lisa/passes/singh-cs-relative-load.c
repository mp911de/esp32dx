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
	return op_is(&block->op[k], IR_OP_LOAD) &&
		   is_only_use_on_straight_path(block, j, k);
}

PASS_COUNT_OPS(singh_cs_relative_load, "singh-cs-relative-load", "SINGH-26",
			   match);
