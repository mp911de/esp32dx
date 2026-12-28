#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_BRCOND) || !equals(op_src2(op), 0)) {
		return false;
	}
	int def = find_writer_through_plain(block, at, op_src(op));
	return arg_is(op_src(op), ARG_REG(IR_ECX)) ||
		   (def >= 0 && op_is(&block->op[def], IR_OP_ZEXT16) &&
			arg_is(op_src(&block->op[def]), ARG_REG(IR_ECX)));
}

PASS_COUNT_OPS(qemu_cx_zero_branches, "qemu-cx-zero-branches", "QEMU-65",
			   match);
