#include "../pass.h"

static bool match(const IrBlock* block, int at, int j) {
	const IrOp *add = &block->op[at], *store = &block->op[j];
	return op_is(add, IR_OP_ADD) && op_width(add) == 32 &&
		   same_arg(op_dest(add), op_src(add)) && fits_imm12(op_src2(add)) &&
		   !same_arg(op_store_value(store), op_addr(store)) &&
		   can_cross(block, at, at + 1, j) && stays_in_insn(block, at, j - 1);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	(void)ir;
	if (!op_is(&block->op[j], IR_OP_STORE)) {
		return CHANGE_NONE;
	}
	int at = find_last_writer(block, j, op_addr(&block->op[j]));
	if (at < 0 || at == j - 1 || !match(block, at, j)) {
		return CHANGE_NONE;
	}
	op_move(block, at, j - 1);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_preindex_st, "gcc-preindex-st", "GCC-08", rewrite,
				RESUME_NEXT);
