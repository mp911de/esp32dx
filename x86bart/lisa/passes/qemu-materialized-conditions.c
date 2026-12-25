#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	bool compares = op_is(op, IR_OP_BRCOND) || op_is(op, IR_OP_MOVCOND) ||
					op_is(op, IR_OP_SETCOND);
	uint64_t value = 0;
	if (!compares || !is_const(op_src2(op), &value) || value) {
		return false;
	}
	int def = find_writer_through_plain(block, at, op_src(op));
	return def >= 0 && op_is(&block->op[def], IR_OP_SETCOND);
}

PASS_COUNT_OPS(qemu_materialized_conditions, "qemu-materialized-conditions",
			   "QEMU-15", match);
