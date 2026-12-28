#include "../pass.h"

static bool match(const IrBlock* block, int at, int j) {
	const IrOp* lui = &block->op[at];
	uint64_t addr = 0;
	return op_is(lui, IR_OP_MOV) && op_width(lui) == 32 &&
		   is_temp(op_dest(lui)) && is_const(op_src(lui), &addr) &&
		   ((uint32_t)addr + 0x800u) >> 12 && can_fuse_ops(block, at, j);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	if (!is_load32(&block->op[j], false)) {
		return CHANGE_NONE;
	}
	int at = find_last_writer(block, j, op_addr(&block->op[j]));
	if (at < 0 || !match(block, at, j)) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_LOAD, ARG_NUM(32), *op_dest(&block->op[j]),
					   *op_src(&block->op[at]), *op_size_arg(&block->op[j])))) {
		return CHANGE_FAILED;
	}
	op_remove(block, at);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_lui_ld, "gcc-lui-ld", "GCC-13", rewrite, RESUME_SAME);
