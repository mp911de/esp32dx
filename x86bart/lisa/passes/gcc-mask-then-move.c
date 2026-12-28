#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t m = 0;
	if (!get_and_mask(&block->op[j], &m)) {
		return CHANGE_NONE;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0) {
		return CHANGE_NONE;
	}
	const IrOp *first = &block->op[j], *second = &block->op[k];
	if (!op_is(second, IR_OP_MOV) || op_width(second) != w) {
		return CHANGE_NONE;
	}
	bool ok = op_is(first, IR_OP_ZEXT8)
				  ? op_replace(ir, block, k,
							   OP(IR_OP_ZEXT8, ARG_NUM(w), *op_dest(second),
								  *op_src(first)))
				  : op_replace(ir, block, k,
							   OP(IR_OP_AND, ARG_NUM(w), *op_dest(second),
								  *op_src(first), *op_src2(first)));
	if (!ok) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_mask_then_move, "gcc-mask-then-move", "GCC-29", rewrite,
				RESUME_START);
