#include "../pass.h"

static bool is_counted_pair(const IrOp* a, const IrOp* b) {
	if (op_is(a, IR_OP_ADD)) {
		return op_is(b, IR_OP_LOAD);
	}
	return op_is(a, IR_OP_SHL) && (op_is(b, IR_OP_SHR) || op_is(b, IR_OP_ADD));
}

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		int use = find_only_reader(block, j);
		if (use < 0 || next_real(block, j) != use ||
			!is_counted_pair(&block->op[j], &block->op[use])) {
			continue;
		}
		count++;
		j = use;
	}
	return count;
}

PASS_COUNT_BLOCKS(celio_effective_ops, "celio-effective-ops", "CELIO-37",
				  match);
