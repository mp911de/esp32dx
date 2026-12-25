#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_OR)) {
		return false;
	}
	for (int side = 0; side < 2; side++) {
		int hi = find_writer_through_plain(block, at, op_side(op, side)),
			lo = find_writer_through_plain(block, at, op_other(op, side));
		uint64_t up = 0, down = 0;
		if (hi < 0 || lo < 0 || !op_is(&block->op[hi], IR_OP_SHL) ||
			!op_is(&block->op[lo], IR_OP_SHR)) {
			continue;
		}
		if (!same_arg(op_src(&block->op[hi]), op_src(&block->op[lo])) ||
			!is_const(op_src2(&block->op[hi]), &up) ||
			!is_const(op_src2(&block->op[lo]), &down)) {
			continue;
		}
		if (up + down == 8 || up + down == 16) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(qemu_narrow_rotates, "qemu-narrow-rotates", "QEMU-52", match);
