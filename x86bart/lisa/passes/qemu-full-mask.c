#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_AND) ||
		!equals(op_src2(op), op_width(op) == 64 ? UINT64_MAX : UINT32_MAX)) {
		return CHANGE_NONE;
	}
	return op_replace(
			   ir, block, at,
			   OP(IR_OP_MOV, *op_width_arg(op), *op_dest(op), *op_src(op)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_full_mask, "qemu-full-mask", "QEMU-39", rewrite,
				RESUME_START);
