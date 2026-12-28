#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t cc_op = 0;
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_FLAGS_C) || !is_const(op_cc_op(op), &cc_op) ||
		cc_op != CC_OP_ADDL) {
		return CHANGE_NONE;
	}
	if (!is_plain_operand(op_cc_dst(op)) || !is_plain_operand(op_cc_src(op))) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_SETCOND, ARG_NUM(32), ARG_COND(IR_LTU),
					   *op_dest(op), *op_cc_dst(op), *op_cc_src(op)))) {
		return CHANGE_FAILED;
	}
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(bochs_carry_from_result, "bochs-carry-from-result", "BOCHS-06",
				rewrite, RESUME_NEXT);
