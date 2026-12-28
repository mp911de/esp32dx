#include <string.h>

#include "../pass.h"

static bool operand_is_loaded(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	for (int i = at - 1; i >= 0 && !op_is(&block->op[i], IR_OP_INSN); i--) {
		const IrOp* load = &block->op[i];
		if (op_is(load, IR_OP_LOAD) && (same_arg(op_dest(load), op_src(op)) ||
										same_arg(op_dest(load), op_src2(op)))) {
			return true;
		}
	}
	return false;
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return (op_is(op, IR_OP_SUB) || op_is(op, IR_OP_AND)) &&
		   arg_is(op_dest(op), ARG_REG(IR_CC_DST)) &&
		   operand_is_loaded(block, j) &&
		   find_flag_branch_in_next_insn(block, j) >= 0;
}

PASS_COUNT_OPS(fog_load_cmp_jump, "fog-load-cmp-jump", "FOG-07", match);
