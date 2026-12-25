#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_XOR) || !same_arg(op_src(op), op_src2(op)) ||
		is_immediate(op_src(op))) {
		return 0;
	}
	return op_replace(ir, block, at,
					  OP(IR_OP_MOV, *op_width_arg(op), *op_dest(op),
						 op_width(op) == 64 ? ARG_WIDE(0) : ARG_CONST(0)))
			   ? 1
			   : -1;
}

PASS_CHANGE_OPS(qemu_xor_zero, "qemu-xor-zero", "QEMU-58", rewrite,
				RESUME_START);
