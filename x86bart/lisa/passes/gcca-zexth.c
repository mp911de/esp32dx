#include "../pass.h"

static bool match(const IrBlock* block, int at, int j) {
	const IrOp *shl = &block->op[at], *shr = &block->op[j];
	uint64_t left = 0, right = 0;
	return op_is(shl, IR_OP_SHL) && op_width(shl) == op_width(shr) &&
		   is_const(op_src2(shl), &left) && is_const(op_src2(shr), &right) &&
		   left == (uint64_t)op_width(shr) - 16 && right == left &&
		   can_fuse_ops(block, at, j);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_SHR)) {
		return 0;
	}
	int at = find_last_writer(block, j, op_src(&block->op[j]));
	if (at < 0 || !match(block, at, j)) {
		return 0;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_ZEXT16, *op_width_arg(&block->op[j]),
					   *op_dest(&block->op[j]), *op_src(&block->op[at])))) {
		return -1;
	}
	op_remove(block, at);
	return 1;
}

PASS_CHANGE_OPS(gcca_zexth, "gcca-zexth", "GCCA-03", rewrite, RESUME_SAME);
