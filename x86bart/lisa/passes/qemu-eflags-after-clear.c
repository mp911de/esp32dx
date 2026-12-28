#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_FLAGS_ALL) || !is_const(op_cc_op(op), &cc_op) ||
		cc_op != CC_OP_CLR) {
		return CHANGE_NONE;
	}
	return op_replace(ir, block, at,
					  OP(IR_OP_MOV, ARG_NUM(32), *op_dest(op), ARG_CONST(0x44)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_eflags_after_clear, "qemu-eflags-after-clear", "QEMU-13",
				rewrite, RESUME_START);
