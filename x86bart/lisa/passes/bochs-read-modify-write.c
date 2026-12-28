#include "../pass.h"

static bool load_is_stored_back(const IrBlock* block, int at) {
	const IrArg* addr = op_addr(&block->op[at]);
	for (int i = at + 1; i < block->nop && !op_is(&block->op[i], IR_OP_INSN);
		 i++) {
		if (op_is(&block->op[i], IR_OP_STORE) &&
			same_arg(op_addr(&block->op[i]), addr)) {
			return true;
		}
		if (op_dest_is(&block->op[i], addr)) {
			return false;
		}
	}
	return false;
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_LOAD) && op->n == 5 && load_is_stored_back(block, j);
}

PASS_COUNT_OPS(bochs_read_modify_write, "bochs-read-modify-write", "BOCHS-14",
			   match);
