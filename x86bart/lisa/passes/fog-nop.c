#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_INSN) && j + 1 < block->nop &&
		   op_is(&block->op[j + 1], IR_OP_INSN);
}

PASS_COUNT_OPS(fog_nop, "fog-nop", "FOG-15", match);
