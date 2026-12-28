#include "../pass.h"

static int find_prev_store(const IrBlock* block, int at) {
	while (--at >= 0) {
		const IrOp* op = &block->op[at];
		if (op_is(op, IR_OP_STORE)) {
			return at;
		}
		if (!op_pure(op) && !op_is(op, IR_OP_INSN) && !op_is(op, IR_OP_LOAD)) {
			return -1;
		}
	}
	return -1;
}

static bool load_repeats_store(const IrBlock* block, int at) {
	const IrOp* load = &block->op[at];
	int from = op_is(load, IR_OP_LOAD) ? find_prev_store(block, at) : -1;
	uint32_t by = 0;
	if (from < 0 || op_bytes(load) != op_bytes(&block->op[from])) {
		return false;
	}
	return add_known_address_difference(block, from, op_addr(&block->op[from]),
										at, op_addr(load), &by) &&
		   !by;
}

static unsigned match(const IrBlock* block, int j) {
	return load_repeats_store(block, j);
}

PASS_COUNT_OPS(fog_load_after_store, "fog-load-after-store", "FOG-39", match);
