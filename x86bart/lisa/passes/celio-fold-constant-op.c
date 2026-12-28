#include "../pass.h"

static bool fold_const_op(IrOpcode name, int w, uint64_t a, uint64_t constant,
						  uint64_t* out) {
	unsigned n = (unsigned)(constant & (uint64_t)(w - 1));
	uint64_t top = w == 32 ? (uint64_t)(int64_t)(int32_t)a : a;
	if (name == IR_OP_SUB) {
		*out = a - constant;
	} else if (name == IR_OP_AND) {
		*out = a & constant;
	} else if (name == IR_OP_OR) {
		*out = a | constant;
	} else if (name == IR_OP_XOR) {
		*out = a ^ constant;
	} else if (name == IR_OP_SHL) {
		*out = a << n;
	} else if (name == IR_OP_SHR) {
		*out = a >> n;
	} else if (name == IR_OP_SAR) {
		*out = (uint64_t)((int64_t)top >> n);
	} else {
		return false;
	}
	return true;
}

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	uint64_t first = 0, second = 0, value = 0;
	if (!op_is(op, IR_OP_MOV) || !is_const(op_src(op), &first)) {
		return CHANGE_NONE;
	}
	int j = find_only_reader(block, i), w = op_width(op);
	if (j < 0) {
		return CHANGE_NONE;
	}
	const IrOp* use = &block->op[j];
	if (use->n != 4 || !op_pure(use) || op_width(use) != w ||
		!same_arg(op_src(use), op_dest(op)) ||
		!is_const(op_src2(use), &second)) {
		return CHANGE_NONE;
	}
	if (!fold_const_op(use->code, w, first, second, &value)) {
		return CHANGE_NONE;
	}
	if (!replace_with_const(ir, block, j, w, op_dest(use), value)) {
		return CHANGE_FAILED;
	}
	op_remove(block, i);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(celio_fold_constant_op, "celio-fold-constant-op", "CELIO-29",
				rewrite, RESUME_SAME);
