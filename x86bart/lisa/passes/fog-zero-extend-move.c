#include <string.h>

#include "../pass.h"

static bool value_fits_byte(const IrBlock* block, int at, const IrArg* value) {
	uint64_t constant = 0;
	for (int i = at - 1; i >= 0; i--) {
		const IrOp* op = &block->op[i];
		if (op_is(op, IR_OP_LABEL)) {
			return false;
		}
		const IrArg* dest = op_dest(op);
		if (!dest || !same_arg(dest, value)) {
			continue;
		}
		if (!straight_between(block, i, at)) {
			return false;
		}
		if (op_is(op, IR_OP_LOAD)) {
			return arg_is(op_size_arg(op), ARG_LOAD(IR_8U));
		}
		if (op_is(op, IR_OP_AND)) {
			return is_const(op_src2(op), &constant) && constant <= 0xff;
		}
		return op_is(op, IR_OP_ZEXT8) || op_is(op, IR_OP_SETCOND);
	}
	return false;
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_ZEXT8) || !is_temp(op_src(op)) ||
		(op_src(op)->wide != 0) != (op_width(op) == 64)) {
		return CHANGE_NONE;
	}
	if (!value_fits_byte(block, j, op_src(op))) {
		return CHANGE_NONE;
	}
	if (!op_replace(
			ir, block, j,
			OP(IR_OP_MOV, *op_width_arg(op), *op_dest(op), *op_src(op)))) {
		return CHANGE_FAILED;
	}
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(fog_zero_extend_move, "fog-zero-extend-move", "FOG-26", rewrite,
				RESUME_NEXT);
