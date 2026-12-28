#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t left = 0, right = 0;
	if (!op_is(&block->op[j], IR_OP_SHL) ||
		!is_const(op_src2(&block->op[j]), &left)) {
		return CHANGE_NONE;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0) {
		return CHANGE_NONE;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	if (!op_is(second, IR_OP_SHR) || op_width(second) != w ||
		!same_arg(op_src(second), op_dest(first)) ||
		!is_const(op_src2(second), &right)) {
		return CHANGE_NONE;
	}
	if (left >= (uint64_t)w || right >= (uint64_t)w) {
		return CHANGE_NONE;
	}
	const IrArg *dest = op_dest(second), *a = op_src(first);
	int l = (int)left, r = (int)right;
	bool ok = r >= l ? op_replace(ir, block, k,
								  OP(IR_OP_EXTRACT, ARG_NUM(w), *dest, *a,
									 ARG_NUM(r - l), ARG_NUM(w - r)))
					 : op_replace(ir, block, k,
								  OP(IR_OP_DEPOSIT, ARG_NUM(w), *dest,
									 w == 64 ? ARG_WIDE(0) : ARG_CONST(0), *a,
									 ARG_NUM(l - r), ARG_NUM(w - l)));
	if (!ok) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_slli_srli, "gcc-slli-srli", "GCC-21", rewrite,
				RESUME_START);
