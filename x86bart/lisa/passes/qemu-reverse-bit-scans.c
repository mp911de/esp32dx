#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_XOR) || !equals(op_src2(op), 0x1f)) {
		return false;
	}
	int def = find_writer_through_plain(block, at, op_src(op));
	return def >= 0 && op_is(&block->op[def], IR_OP_CLZ);
}

PASS_COUNT_OPS(qemu_reverse_bit_scans, "qemu-reverse-bit-scans", "QEMU-64",
			   match);
