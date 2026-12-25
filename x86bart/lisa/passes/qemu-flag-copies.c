#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_MOV) || (!is_temp_or_reg(op_src(op)))) {
		return false;
	}
	return is_flag_reg(op_dest(op));
}

PASS_COUNT_OPS(qemu_flag_copies, "qemu-flag-copies", "QEMU-09", match);
