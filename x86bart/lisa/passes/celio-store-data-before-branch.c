#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	const IrArg* dest = op_dest(op);
	bool branch = false;
	if (!op_pure(op) || !dest || !is_temp(dest) ||
		count_readers(block, dest, 0, block->nop) != 1) {
		return false;
	}
	for (int k = j + 1; k < block->nop; k++) {
		const IrOp* use = &block->op[k];
		if (op_reads(use, dest)) {
			return branch && op_is(use, IR_OP_STORE) &&
				   same_arg(op_store_value(use), dest);
		}
		if (op_is(use, IR_OP_LABEL) || op_is(use, IR_OP_BR) ||
			op_is(use, IR_OP_JUMP)) {
			return false;
		}
		branch |= op_is(use, IR_OP_BRCOND);
	}
	return false;
}

PASS_COUNT_OPS(celio_store_data_before_branch, "celio-store-data-before-branch",
			   "CELIO-60", match);
