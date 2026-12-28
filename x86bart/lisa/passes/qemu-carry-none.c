#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_FLAGS_C) || !is_const(op_cc_op(op), &cc_op) ||
		!((cc_op >= CC_OP_LOGICB && cc_op <= CC_OP_LOGICL) ||
		  cc_op == CC_OP_CLR)) {
		return CHANGE_NONE;
	}
	return op_replace(ir, block, at,
					  OP(IR_OP_MOV, ARG_NUM(32), *op_dest(op), ARG_CONST(0x0)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_carry_none, "qemu-carry-none", "QEMU-18", rewrite,
				RESUME_START);
