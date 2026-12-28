#include "../pass.h"

static bool match(const IrBlock* block, int at, int j) {
	const IrOp *shl = &block->op[at], *shr = &block->op[j];
	uint64_t left = 0, right = 0;
	return op_is(shl, IR_OP_SHL) && op_width(shl) == 64 &&
		   op_width(shr) == 64 && is_const(op_src2(shl), &left) &&
		   is_const(op_src2(shr), &right) && left == 32 && right == 32 &&
		   can_fuse_ops(block, at, j);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_SHR)) {
		return CHANGE_NONE;
	}
	int at = find_last_writer(block, j, op_src(&block->op[j]));
	if (at < 0 || !match(block, at, j)) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_ZEXT32, ARG_NUM(64), *op_dest(&block->op[j]),
					   *op_src(&block->op[at])))) {
		return CHANGE_FAILED;
	}
	op_remove(block, at);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_zextw, "gcc-zextw", "GCC-01", rewrite, RESUME_SAME);
