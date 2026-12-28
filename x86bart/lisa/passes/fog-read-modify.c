#include "../pass.h"

static bool load_feeds_arithmetic(const IrBlock* block, int at) {
	static const IrOpcode names[] = {IR_OP_ADD, IR_OP_SUB, IR_OP_AND, IR_OP_OR,
									 IR_OP_XOR};
	const IrArg* value = op_dest(&block->op[at]);
	for (int i = at + 1; i < block->nop && !op_is(&block->op[i], IR_OP_INSN);
		 i++) {
		if (!op_reads(&block->op[i], value) ||
			op_is(&block->op[i], IR_OP_MOV)) {
			continue;
		}
		for (size_t k = 0; k < sizeof names / sizeof *names; k++) {
			if (op_is(&block->op[i], names[k])) {
				return true;
			}
		}
		return false;
	}
	return false;
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_LOAD) && op->n == 4 &&
		   load_feeds_arithmetic(block, j);
}

PASS_COUNT_OPS(fog_read_modify, "fog-read-modify", "FOG-17", match);
