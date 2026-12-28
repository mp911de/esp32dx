#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_SHL) && !op_is(op, IR_OP_SHR) &&
		!op_is(op, IR_OP_SAR) && !op_is(op, IR_OP_ROTL) &&
		!op_is(op, IR_OP_ROTR)) {
		return CHANGE_NONE;
	}
	if (!equals(op_src2(op), 0)) {
		return CHANGE_NONE;
	}
	return op_replace(
			   ir, block, at,
			   OP(IR_OP_MOV, *op_width_arg(op), *op_dest(op), *op_src(op)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_zero_shift, "qemu-zero-shift", "QEMU-49", rewrite,
				RESUME_START);
