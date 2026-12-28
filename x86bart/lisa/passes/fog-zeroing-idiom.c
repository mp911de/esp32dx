#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if ((!op_is(op, IR_OP_XOR) && !op_is(op, IR_OP_SUB)) ||
		!same_arg(op_src(op), op_src2(op))) {
		return CHANGE_NONE;
	}
	if (!is_temp_or_reg(op_src(op))) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_MOV, *op_width_arg(op), *op_dest(op),
					   op_width(op) == 64 ? ARG_WIDE(0) : ARG_CONST(0)))) {
		return CHANGE_FAILED;
	}
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(fog_zeroing_idiom, "fog-zeroing-idiom", "FOG-29", rewrite,
				RESUME_NEXT);
