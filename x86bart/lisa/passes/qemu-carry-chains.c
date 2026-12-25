#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_ADD) && !op_is(op, IR_OP_SUB)) {
		return false;
	}
	for (int side = 0; side < 2; side++) {
		int def = find_writer_through_plain(block, at, op_side(op, side));
		if (def < 0) {
			continue;
		}
		const IrOp* from = &block->op[def];
		if (op_is(from, IR_OP_FLAGS_C) ||
			(op_is(from, IR_OP_SETCOND) &&
			 arg_is(op_cond(from), ARG_COND(IR_LTU)))) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(qemu_carry_chains, "qemu-carry-chains", "QEMU-40", match);
