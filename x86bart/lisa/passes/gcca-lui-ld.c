#include "../pass.h"

static bool match(const IrBlock* block, int at, int j) {
	const IrOp* lui = &block->op[at];
	uint64_t addr = 0;
	return op_is(lui, IR_OP_MOV) && op_width(lui) == 32 &&
		   is_temp(op_dest(lui)) && is_const(op_src(lui), &addr) &&
		   ((uint32_t)addr + 0x800u) >> 12 && can_fuse_ops(block, at, j);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	if (!is_word_load(&block->op[j], false)) {
		return 0;
	}
	int at = find_last_writer(block, j, op_addr(&block->op[j]));
	if (at < 0 || !match(block, at, j)) {
		return 0;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_LOAD, ARG_NUM(32), *op_dest(&block->op[j]),
					   *op_src(&block->op[at]), *op_size_arg(&block->op[j])))) {
		return -1;
	}
	op_remove(block, at);
	return 1;
}

PASS_CHANGE_OPS(gcca_lui_ld, "gcca-lui-ld", "GCCA-13", rewrite, RESUME_SAME);
