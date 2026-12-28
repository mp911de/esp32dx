#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_FLAGS_C) || !is_const(op_cc_op(op), &cc_op) ||
		!(cc_op >= CC_OP_SHLB && cc_op <= CC_OP_SHLL)) {
		return CHANGE_NONE;
	}
	return op_replace(
			   ir, block, at,
			   OP(IR_OP_EXTRACT, ARG_NUM(32), *op_dest(op), *op_cc_src(op),
				  ARG_NUM((8 << (cc_op - CC_OP_SHLB)) - 1), ARG_NUM(1)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_carry_shl, "qemu-carry-shl", "QEMU-20", rewrite,
				RESUME_START);
