#include "../pass.h"

static bool is_identity_op(const IrOp* op) {
	static const IrOpcode zero[] = {
		IR_OP_ADD, IR_OP_SUB, IR_OP_OR,   IR_OP_XOR,  IR_OP_SHL,
		IR_OP_SHR, IR_OP_SAR, IR_OP_ROTL, IR_OP_ROTR, IR_OP_ANDC};
	uint64_t constant = 0;
	if (op->n != 4 || !op_pure(op) || !is_temp_or_reg(op_src(op)) ||
		!is_const(op_src2(op), &constant)) {
		return false;
	}
	if (op_is(op, IR_OP_MUL)) {
		return constant == 1;
	}
	if (op_is(op, IR_OP_AND)) {
		return constant == (op_width(op) == 64 ? UINT64_MAX : UINT32_MAX);
	}
	for (size_t i = 0; i < sizeof zero / sizeof *zero; i++) {
		if (op_is(op, zero[i])) {
			return constant == 0;
		}
	}
	return false;
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!is_identity_op(op)) {
		return CHANGE_NONE;
	}
	if (!op_replace(
			ir, block, j,
			OP(IR_OP_MOV, *op_width_arg(op), *op_dest(op), *op_src(op)))) {
		return CHANGE_FAILED;
	}
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(bochs_neutral_op, "bochs-neutral-op", "BOCHS-10", rewrite,
				RESUME_NEXT);
