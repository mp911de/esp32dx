#include "../pass.h"

static bool defined_before(const IrBlock* block, int at, const IrArg* value) {
	if (is_reg(value)) {
		return true;
	}
	for (int k = 0; k < at; k++) {
		if (op_writes(&block->op[k], value)) {
			return true;
		}
	}
	return false;
}

static bool is_usable_operand(const IrArg* value) {
	uint64_t constant = 0;
	return !is_immediate(value) || is_const(value, &constant);
}

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	if (!op_is(op, IR_OP_BRCOND) || i + 2 >= block->nop) {
		return 0;
	}
	const IrOp *mov = &block->op[i + 1], *label = &block->op[i + 2];
	if (!op_is(mov, IR_OP_MOV) || op_width(mov) != op_width(op)) {
		return 0;
	}
	if (!op_is(label, IR_OP_LABEL) ||
		!same_arg(op_label(label), op_target(op)) ||
		!defined_before(block, i, op_dest(mov))) {
		return 0;
	}
	if (!is_usable_operand(op_src(op)) || !is_usable_operand(op_src2(op)) ||
		!is_usable_operand(op_src(mov))) {
		return 0;
	}
	const IrArg* dest = op_dest(mov);
	if (!op_replace(
			ir, block, i + 1,
			OP(IR_OP_MOVCOND, ARG_NUM(op_width(op)), *op_cond(op), *dest,
			   *op_src(op), *op_src2(op), *dest, *op_src(mov)))) {
		return -1;
	}
	op_remove(block, i);
	return 1;
}

PASS_CHANGE_OPS(celio_conditional_move, "celio-conditional-move", "CELIO-70",
				rewrite, RESUME_SAME);
