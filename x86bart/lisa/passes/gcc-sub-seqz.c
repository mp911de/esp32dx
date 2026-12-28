#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t zero = 0;
	if (!op_is(&block->op[j], IR_OP_SUB)) {
		return CHANGE_NONE;
	}
	int k = find_fusion_partner(block, j);
	if (k < 0) {
		return CHANGE_NONE;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	if (!op_is(second, IR_OP_SETCOND) || op_width(second) != op_width(first)) {
		return CHANGE_NONE;
	}
	if (!arg_is(op_cond(second), ARG_COND(IR_EQ)) &&
		!arg_is(op_cond(second), ARG_COND(IR_NE))) {
		return CHANGE_NONE;
	}
	if (!same_arg(op_src(second), op_dest(first)) ||
		!is_const(op_src2(second), &zero) || zero) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, k,
					OP(IR_OP_SETCOND, *op_width_arg(second), *op_cond(second),
					   *op_dest(second), *op_src(first), *op_src2(first)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_sub_seqz, "gcc-sub-seqz", "GCC-27", rewrite, RESUME_START);
