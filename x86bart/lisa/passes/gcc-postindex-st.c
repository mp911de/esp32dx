#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	(void)ir;
	if (!op_is(&block->op[j], IR_OP_STORE) ||
		!is_temp_or_reg(op_addr(&block->op[j])) ||
		same_arg(op_store_value(&block->op[j]), op_addr(&block->op[j]))) {
		return CHANGE_NONE;
	}
	int at = find_base_update(block, op_addr(&block->op[j]), j);
	if (at < 0 || at == j + 1 || !can_cross(block, at, j + 1, at) ||
		!stays_in_insn(block, at, j + 1)) {
		return CHANGE_NONE;
	}
	op_move(block, at, j + 1);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_postindex_st, "gcc-postindex-st", "GCC-10", rewrite,
				RESUME_NEXT);
