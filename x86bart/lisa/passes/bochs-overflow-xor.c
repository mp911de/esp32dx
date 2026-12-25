#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	bool mask = op_is(op, IR_OP_AND) && arg_is(op_src2(op), ARG_CONST(0x800));
	bool shift = op_is(op, IR_OP_SHR) && (arg_is(op_src2(op), ARG_CONST(0xb)) ||
										  arg_is(op_src2(op), ARG_CONST(0x4)));
	return (mask || shift) && flags_evaluated(block, j);
}

PASS_COUNT_OPS(bochs_overflow_xor, "bochs-overflow-xor", "BOCHS-08", match);
