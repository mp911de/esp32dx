#include "../pass.h"

static bool fold_const_op(IrCode name, int w, uint64_t a, uint64_t constant,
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
		return 0;
	}
	int j = find_only_reader(block, i), w = op_width(op);
	if (j < 0) {
		return 0;
	}
	const IrOp* use = &block->op[j];
	if (use->n != 4 || !op_pure(use) || op_width(use) != w ||
		!same_arg(op_src(use), op_dest(op)) ||
		!is_const(op_src2(use), &second)) {
		return 0;
	}
	if (!fold_const_op(use->code, w, first, second, &value)) {
		return 0;
	}
	if (!replace_with_const(ir, block, j, w, op_dest(use), value)) {
		return -1;
	}
	op_remove(block, i);
	return 1;
}

PASS_CHANGE_OPS(celio_immediate_op, "celio-immediate-op", "CELIO-29", rewrite,
				RESUME_SAME);
