#include <string.h>

#include "../pass.h"

static bool adds_one_or_minus_one(const IrOp* op) {
	uint64_t constant = 0;
	return op_is(op, IR_OP_ADD) && is_const(op_src2(op), &constant) &&
		   (constant == 1 || constant == UINT32_MAX);
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return adds_one_or_minus_one(op) &&
		   !arg_is(op_dest(op), ARG_REG(IR_CC_DST)) &&
		   find_flag_branch_in_next_insn(block, j) >= 0;
}

PASS_COUNT_OPS(fog_inc_dec_jump, "fog-inc-dec-jump", "FOG-04", match);
