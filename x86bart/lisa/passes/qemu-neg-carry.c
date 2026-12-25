#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	bool compares = op_is(op, IR_OP_BRCOND) || op_is(op, IR_OP_SETCOND) ||
					op_is(op, IR_OP_MOVCOND);
	uint64_t zero = 0;
	if (!compares) {
		return 0;
	}
	bool below = arg_is(op_cond(op), ARG_COND(IR_LTU)),
		 above = arg_is(op_cond(op), ARG_COND(IR_GTU));
	if (!below && !above) {
		return 0;
	}
	const IrArg *none = op_side(op, !below), *value = op_side(op, below),
				*w = op_width_arg(op);
	if (!is_const(none, &zero) || zero) {
		return 0;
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
	return done ? 1 : -1;
}

PASS_CHANGE_OPS(qemu_neg_carry, "qemu-neg-carry", "QEMU-11", rewrite,
				RESUME_START);
