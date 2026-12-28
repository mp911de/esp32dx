#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrArg* dest = op_dest(&block->op[j]);
	if (!op_pure(&block->op[j]) || !dest || !is_reg(dest)) {
		return false;
	}
	int use = next_real(block, j);
	if (use < 0 || !op_reads(&block->op[use], dest) ||
		!op_names_its_writes(&block->op[use])) {
		return false;
	}
	const IrArg* to = op_dest(&block->op[use]);
	if (!to || same_arg(to, dest)) {
		return false;
	}
	for (int k = use + 1; k < block->nop; k++) {
		const IrOp* op = &block->op[k];
		if (!op_names_its_writes(op) || op_reads(op, dest) ||
			op_is(op, IR_OP_READ_EFLAGS)) {
			return false;
		}
		if (op_is(op, IR_OP_LABEL) || op_is(op, IR_OP_BR) ||
			op_is(op, IR_OP_BRCOND) || op_is(op, IR_OP_JUMP)) {
			return false;
		}
		if (op_dest_is(op, dest)) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(celio_missed_clobber, "celio-missed-clobber", "CELIO-36", match);
