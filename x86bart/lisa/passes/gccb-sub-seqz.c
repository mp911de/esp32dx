#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t zero = 0;
	if (!op_is(&block->op[j], IR_OP_SUB)) {
		return 0;
	}
	int k = find_fusion_partner(block, j);
	if (k < 0) {
		return 0;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	if (!op_is(second, IR_OP_SETCOND) || op_width(second) != op_width(first)) {
		return 0;
	}
	if (!arg_is(op_cond(second), ARG_COND(IR_EQ)) &&
		!arg_is(op_cond(second), ARG_COND(IR_NE))) {
		return 0;
	}
	if (!same_arg(op_src(second), op_dest(first)) ||
		!is_const(op_src2(second), &zero) || zero) {
		return 0;
	}
	if (!op_replace(ir, block, k,
					OP(IR_OP_SETCOND, *op_width_arg(second), *op_cond(second),
					   *op_dest(second), *op_src(first), *op_src2(first)))) {
		return -1;
	}
	op_remove(block, j);
	return 1;
}

PASS_CHANGE_OPS(gccb_sub_seqz, "gccb-sub-seqz", "GCCB-13", rewrite,
				RESUME_START);
