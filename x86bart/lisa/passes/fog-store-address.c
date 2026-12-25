#include "../pass.h"

static bool address_is_sum(const IrBlock* block, int at) {
	const IrArg* addr = op_addr(&block->op[at]);
	if (!is_temp(addr)) {
		return false;
	}
	int def = find_writer_in_insn(block, at, addr);
	return def >= 0 && op_is(&block->op[def], IR_OP_ADD);
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_STORE) && address_is_sum(block, j);
}

PASS_COUNT_OPS(fog_store_address, "fog-store-address", "FOG-16", match);
