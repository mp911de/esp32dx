#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	(void)ir;
	if (!op_is(&block->op[j], IR_OP_STORE) ||
		!is_temp_or_reg(op_addr(&block->op[j])) ||
		same_arg(op_store_value(&block->op[j]), op_addr(&block->op[j]))) {
		return 0;
	}
	int at = find_base_update(block, op_addr(&block->op[j]), j);
	if (at < 0 || at == j + 1 || !can_cross(block, at, j + 1, at) ||
		!stays_in_insn(block, at, j + 1)) {
		return 0;
	}
	op_move(block, at, j + 1);
	return 1;
}

PASS_CHANGE_OPS(gcca_postindex_st, "gcca-postindex-st", "GCCA-10", rewrite,
				RESUME_NEXT);
