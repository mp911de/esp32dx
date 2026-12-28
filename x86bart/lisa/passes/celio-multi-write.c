#include "../pass.h"

static unsigned written_reg_mask(const IrOp* op) {
	if (op_is(op, IR_OP_DIV) || op_is(op, IR_OP_IDIV)) {
		return 5;
	}
	if (op_is(op, IR_OP_AAM) || op_is(op, IR_OP_AAD) || op_is(op, IR_OP_AAA) ||
		op_is(op, IR_OP_AAS) || op_is(op, IR_OP_DAA) || op_is(op, IR_OP_DAS)) {
		return 1;
	}
	if (op_is(op, IR_OP_LCALL16)) {
		return 16;
	}
	const IrArg* dest = op_dest(op);
	return dest && is_reg(dest) && dest->value <= IR_EDI ? 1u << dest->value
														 : 0;
}

static unsigned match(const IrBlock* block, int j) {
	unsigned mask = 0;
	if (!op_is(&block->op[j], IR_OP_INSN)) {
		return false;
	}
	for (int k = j + 1; k < block->nop && !op_is(&block->op[k], IR_OP_INSN);
		 k++) {
		mask |= written_reg_mask(&block->op[k]);
	}
	return (mask & (mask - 1)) != 0;
}

PASS_COUNT_OPS(celio_multi_write, "celio-multi-write", "CELIO-50", match);
