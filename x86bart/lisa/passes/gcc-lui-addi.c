#include "../pass.h"

static bool match(const IrBlock* block, int at, int j, uint64_t* high,
				  uint64_t* low) {
	const IrOp *lui = &block->op[at], *add = &block->op[j];
	return op_is(lui, IR_OP_MOV) && op_width(lui) == 32 &&
		   is_const(op_src(lui), high) && *high && !(*high & 0xfff) &&
		   is_const(op_src2(add), low) && (uint32_t)*low + 0x800u < 0x1000u &&
		   can_fuse_ops(block, at, j);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_ADD) || op_width(&block->op[j]) != 32) {
		return CHANGE_NONE;
	}
	int at = find_last_writer(block, j, op_src(&block->op[j]));
	uint64_t high = 0, low = 0;
	if (at < 0 || !match(block, at, j, &high, &low)) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, j,
					OP(IR_OP_MOV, ARG_NUM(32), *op_dest(&block->op[j]),
					   ARG_CONST((unsigned)(uint32_t)(high + low))))) {
		return CHANGE_FAILED;
	}
	op_remove(block, at);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_lui_addi, "gcc-lui-addi", "GCC-11", rewrite, RESUME_SAME);
