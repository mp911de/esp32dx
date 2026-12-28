#include "../pass.h"

static bool decimal_adjust(const IrOp* op) {
	return op_is(op, IR_OP_AAA) || op_is(op, IR_OP_AAS) ||
		   op_is(op, IR_OP_DAA) || op_is(op, IR_OP_DAS);
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return decimal_adjust(op) ||
		   (op_is(op, IR_OP_AND) && arg_is(op_src2(op), ARG_CONST(0x10)) &&
			source_is_flags_all(block, j));
}

PASS_COUNT_OPS(bochs_adjust_flag_reads, "bochs-adjust-flag-reads", "BOCHS-07",
			   match);
