#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	return op_is(op, IR_OP_AND) && equals(op_src2(op), 0x41) &&
		   is_flags_word(block, at, op_src(op));
}

PASS_COUNT_OPS(qemu_carry_zero_tests, "qemu-carry-zero-tests", "QEMU-32",
			   match);
