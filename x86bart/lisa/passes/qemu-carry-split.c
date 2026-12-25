#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_FLAGS_C) || !is_const(op_cc_op(op), &cc_op) ||
		!(cc_op == CC_OP_ADCX || cc_op == CC_OP_ADCOX)) {
		return 0;
	}
	return op_replace(ir, block, at,
					  OP(IR_OP_MOV, ARG_NUM(32), *op_dest(op), *op_cc_dst(op)))
			   ? 1
			   : -1;
}

PASS_CHANGE_OPS(qemu_carry_split, "qemu-carry-split", "QEMU-23", rewrite,
				RESUME_START);
