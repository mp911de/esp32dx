#include "../pass.h"

static bool match(const IrBlock* block, int at, int j, uint64_t* right) {
	const IrOp *shl = &block->op[at], *shr = &block->op[j];
	uint64_t left = 0;
	return op_is(shl, IR_OP_SHL) && op_width(shl) == 64 &&
		   op_width(shr) == 64 && is_const(op_src2(shl), &left) &&
		   is_const(op_src2(shr), right) && left == 32 && *right < 32 &&
		   can_fuse_ops(block, at, j);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_SHR)) {
		return 0;
	}
	int at = find_last_writer(block, j, op_src(&block->op[j]));
	uint64_t right = 0;
	if (at < 0 || !match(block, at, j, &right)) {
		return 0;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_DEPOSIT, ARG_NUM(64), *op_dest(&block->op[j]),
					   ARG_WIDE(0x0), *op_src(&block->op[at]),
					   ARG_NUM(32 - (unsigned)right), ARG_NUM(32)))) {
		return -1;
	}
	op_remove(block, at);
	return 1;
}

PASS_CHANGE_OPS(gcca_zextws, "gcca-zextws", "GCCA-02", rewrite, RESUME_SAME);
