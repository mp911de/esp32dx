#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_AND) ||
		(!equals(op_src2(op), 0x80) && !equals(op_src2(op), 0xc0))) {
		return false;
	}
	int mix = find_writer_through_plain(block, at, op_src(op));
	if (mix < 0 || !op_is(&block->op[mix], IR_OP_XOR)) {
		return false;
	}
	for (int side = 0; side < 2; side++) {
		int shift = find_writer_through_plain(block, mix,
											  op_side(&block->op[mix], side));
		if (shift < 0 || !op_is(&block->op[shift], IR_OP_SHR) ||
			!equals(op_src2(&block->op[shift]), 4)) {
			continue;
		}
		if (same_arg(op_src(&block->op[shift]),
					 op_other(&block->op[mix], side))) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(qemu_signed_from_flags, "qemu-signed-from-flags", "QEMU-33",
			   match);
