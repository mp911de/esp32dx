#include <string.h>

#include "../pass.h"

static bool operand_is_one_or_minus_one(const IrOp* op) {
	uint64_t constant = 0;
	return is_const(op_src2(op), &constant) &&
		   (constant == 1 || constant == UINT32_MAX);
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return (op_is(op, IR_OP_ADD) || op_is(op, IR_OP_SUB)) &&
		   !arg_is(op_dest(op), ARG_REG(IR_CC_DST)) &&
		   !operand_is_one_or_minus_one(op) &&
		   find_flag_branch_in_next_insn(block, j) >= 0;
}

PASS_COUNT_OPS(fog_add_sub_jump, "fog-add-sub-jump", "FOG-03", match);
