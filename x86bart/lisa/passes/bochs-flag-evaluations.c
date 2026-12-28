#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_FLAGS_ALL) || op_is(op, IR_OP_FLAGS_C) ||
		   op_is(op, IR_OP_READ_EFLAGS);
}

PASS_COUNT_OPS(bochs_flag_evaluations, "bochs-flag-evaluations", "BOCHS-01",
			   match);
