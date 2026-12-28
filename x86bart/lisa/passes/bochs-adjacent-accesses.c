#include "../pass.h"

static int find_next_memory_access(const IrBlock* block, int at) {
	while (++at < block->nop) {
		const IrOp* op = &block->op[at];
		if (op_accesses_memory(op)) {
			return at;
		}
		if (!op_pure(op) && !op_is(op, IR_OP_INSN)) {
			return -1;
		}
	}
	return -1;
}

static bool accesses_are_adjacent(const IrBlock* block, int at) {
	const IrOp* one = &block->op[at];
	int next =
		op_accesses_memory(one) ? find_next_memory_access(block, at) : -1;
	uint32_t by = 0;
	if (next < 0 || !op_is(&block->op[next], one->code) ||
		op_bytes(one) != op_bytes(&block->op[next])) {
		return false;
	}
	if (!add_known_address_difference(block, at, op_addr(one), next,
									  op_addr(&block->op[next]), &by)) {
		return false;
	}
	return by == (uint32_t)op_bytes(one) || by == -(uint32_t)op_bytes(one);
}

static unsigned match(const IrBlock* block, int j) {
	return accesses_are_adjacent(block, j);
}

PASS_COUNT_OPS(bochs_adjacent_accesses, "bochs-adjacent-accesses", "BOCHS-11",
			   match);
