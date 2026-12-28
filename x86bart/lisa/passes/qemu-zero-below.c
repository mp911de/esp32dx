#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	bool compares = op_is(op, IR_OP_BRCOND) || op_is(op, IR_OP_SETCOND) ||
					op_is(op, IR_OP_MOVCOND);
	uint64_t zero = 0;
	if (!compares) {
		return CHANGE_NONE;
	}
	bool below = arg_is(op_cond(op), ARG_COND(IR_LTU)),
		 above = arg_is(op_cond(op), ARG_COND(IR_GTU));
	if (!below && !above) {
		return CHANGE_NONE;
	}
	const IrArg *none = op_side(op, !below), *value = op_side(op, below),
				*w = op_width_arg(op);
	if (!is_const(none, &zero) || zero) {
		return CHANGE_NONE;
	}
	bool done = false;
	if (op_is(op, IR_OP_BRCOND)) {
		done = op_replace(ir, block, at,
						  OP(IR_OP_BRCOND, *w, ARG_COND(IR_NE), *value, *none,
							 *op_target(op)));
	} else if (op_is(op, IR_OP_SETCOND)) {
		done = op_replace(ir, block, at,
						  OP(IR_OP_SETCOND, *w, ARG_COND(IR_NE), *op_dest(op),
							 *value, *none));
	} else {
		done = op_replace(
			ir, block, at,
			OP(IR_OP_MOVCOND, *w, ARG_COND(IR_NE), *op_dest(op), *value, *none,
			   *op_true_value(op), *op_false_value(op)));
	}
	return done ? CHANGE_DONE : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_zero_below, "qemu-zero-below", "QEMU-11", rewrite,
				RESUME_START);
