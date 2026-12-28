#include <string.h>

#include "../pass.h"

static bool is_test_against_itself(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_MOV) || !arg_is(op_dest(op), ARG_REG(IR_CC_DST)) ||
		!is_reg(op_src(op))) {
		return false;
	}
	return find_writer_in_insn(block, at, op_src(op)) < 0;
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return ((op_is(op, IR_OP_AND) && arg_is(op_dest(op), ARG_REG(IR_CC_DST))) ||
			is_test_against_itself(block, j)) &&
		   find_flag_branch_in_next_insn(block, j) >= 0;
}

PASS_COUNT_OPS(fog_test_jump, "fog-test-jump", "FOG-02", match);
