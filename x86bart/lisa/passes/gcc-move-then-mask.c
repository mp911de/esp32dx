#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t constant = 0, m = 0;
	bool move = op_is(&block->op[j], IR_OP_MOV),
		 add = op_is(&block->op[j], IR_OP_ADD);
	if (!move && !add) {
		return CHANGE_NONE;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0) {
		return CHANGE_NONE;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	if (!get_and_mask(second, &m) || op_width(second) != w ||
		!same_arg(op_src(second), op_dest(first))) {
		return CHANGE_NONE;
	}
	const IrArg *dest = op_dest(second), *a = op_src(first);
	bool ok = false;
	if (move && is_const(a, &constant)) {
		ok = op_replace(
			ir, block, k,
			OP(IR_OP_MOV, ARG_NUM(w), *dest,
			   w == 64 ? ARG_WIDE(constant & m) : ARG_CONST(constant & m)));
	} else if ((!is_temp_or_reg(a)) ||
			   (add && (!is_const(op_src2(first), &constant) || (m & (m + 1)) ||
						(constant & m)))) {
		return CHANGE_NONE;
	} else if (op_is(second, IR_OP_ZEXT8)) {
		ok = op_replace(ir, block, k, OP(IR_OP_ZEXT8, ARG_NUM(w), *dest, *a));
	} else {
		ok = op_replace(ir, block, k,
						OP(IR_OP_AND, ARG_NUM(w), *dest, *a, *op_src2(second)));
	}
	if (!ok) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_move_then_mask, "gcc-move-then-mask", "GCC-28", rewrite,
				RESUME_START);
