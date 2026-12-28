#include <string.h>

#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return (op_is(op, IR_OP_OR) || op_is(op, IR_OP_XOR)) &&
		   !arg_is(op_dest(op), ARG_REG(IR_CC_DST)) &&
		   find_flag_branch_in_next_insn(block, j) >= 0;
}

PASS_COUNT_OPS(fog_or_xor_jump, "fog-or-xor-jump", "FOG-06", match);
