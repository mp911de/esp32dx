#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int i) {
	const IrOp* op = &block->op[i];
	uint64_t left = 0, right = 0;
	if (!op_is(op, IR_OP_SHL) || !is_const(op_src2(op), &left)) {
		return CHANGE_NONE;
	}
	int j = find_only_reader(block, i), w = op_width(op);
	if (j < 0 || !left || left >= (uint64_t)w) {
		return CHANGE_NONE;
	}
	const IrOp* use = &block->op[j];
	if (!op_is(use, IR_OP_SHR) || op_width(use) != w ||
		!same_arg(op_src(use), op_dest(op))) {
		return CHANGE_NONE;
	}
	if (!is_const(op_src2(use), &right) || left != right ||
		!unwritten_between(block, i, j, op_src(op))) {
		return CHANGE_NONE;
	}
	int keep = w - (int)left;
	bool done = keep == 8 || keep == 16 || keep == 32
					? op_replace(ir, block, j,
								 OP(keep == 8    ? IR_OP_ZEXT8
									: keep == 16 ? IR_OP_ZEXT16
												 : IR_OP_ZEXT32,
									ARG_NUM(w), *op_dest(use), *op_src(op)))
					: op_replace(ir, block, j,
								 OP(IR_OP_EXTRACT, ARG_NUM(w), *op_dest(use),
									*op_src(op), ARG_NUM(0), ARG_NUM(keep)));
	if (!done) {
		return CHANGE_FAILED;
	}
	op_remove(block, i);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(celio_clear_upper_bits, "celio-clear-upper-bits", "CELIO-25",
				rewrite, RESUME_SAME);
