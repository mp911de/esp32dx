#include "../pass.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	int length = 0;
	for (int j = 0; j < block->nop; j++) {
		const IrOp* op = &block->op[j];
		if (op_is(op, IR_OP_INSN)) {
			continue;
		}
		if (op_pure(op)) {
			length++;
			continue;
		}
		if (length && (op_is(op, IR_OP_LOAD) || op_is(op, IR_OP_STORE) ||
					   op_is(op, IR_OP_BR) || op_is(op, IR_OP_BRCOND) ||
					   op_is(op, IR_OP_JUMP))) {
			count++;
		}
		length = 0;
	}
	return count;
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	return sum_block_matches(ir, matches, match);
}

const PassInfo pass_ho_arith_memory_branch = {"ho-arith-memory-branch", "HO-05",
											  PASS_REPORT, run};
