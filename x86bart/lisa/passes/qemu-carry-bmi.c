#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	return op_is(op, IR_OP_FLAGS_C) && is_const(op_cc_op(op), &cc_op) &&
		   cc_op >= CC_OP_BMILGB && cc_op <= CC_OP_BMILGL;
}

PASS_COUNT_OPS(qemu_carry_bmi, "qemu-carry-bmi", "QEMU-22", match);
