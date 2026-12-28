#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_FLAGS_C) || !is_const(op_cc_op(op), &cc_op) ||
		!(cc_op == CC_OP_ADCX || cc_op == CC_OP_ADCOX)) {
		return CHANGE_NONE;
	}
	return op_replace(ir, block, at,
					  OP(IR_OP_MOV, ARG_NUM(32), *op_dest(op), *op_cc_dst(op)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_carry_after_rotate, "qemu-carry-after-rotate", "QEMU-23",
				rewrite, RESUME_START);
