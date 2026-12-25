#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* first = &block->op[j];
	uint64_t high = 0, low = 0;
	int k = next_real(block, j);
	if (k < 0 || !op_is(first, IR_OP_MOV) || !is_const(op_src(first), &high) ||
		!op_is(&block->op[k], IR_OP_ADD)) {
		return 0;
	}
	const IrOp* second = &block->op[k];
	if (op_width(second) != op_width(first) ||
		!same_arg(op_src(second), op_dest(first)) ||
		!is_const(op_src2(second), &low) || !is_single_use(block, j, k)) {
		return 0;
	}
	bool done =
		op_width(second) == 64
			? op_replace(ir, block, k,
						 OP(IR_OP_MOV, ARG_NUM(64), *op_dest(second),
							ARG_WIDE((unsigned long long)(high + low))))
			: op_replace(ir, block, k,
						 OP(IR_OP_MOV, ARG_NUM(32), *op_dest(second),
							ARG_CONST((unsigned)(uint32_t)(high + low))));
	if (!done) {
		return -1;
	}
	op_remove(block, j);
	return 1;
}

PASS_CHANGE_OPS(singh_load_immediate, "singh-load-immediate", "SINGH-22",
				rewrite, RESUME_SAME);
