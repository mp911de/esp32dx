#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return ((op_is(op, IR_OP_AND) && arg_is(op_src2(op), ARG_CONST(0x4))) ||
			(op_is(op, IR_OP_SHR) && arg_is(op_src2(op), ARG_CONST(0x2)))) &&
		   source_is_flags_all(block, j);
}

PASS_COUNT_OPS(bochs_parity_flag_reads, "bochs-parity-flag-reads", "BOCHS-05",
			   match);
