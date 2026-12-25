#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_DEPOSIT) || !is_reg(op_dest(op)) ||
		!same_arg(op_dest(op), op_src(op))) {
		return false;
	}
	return arg_is(op_len(op), ARG_NUM(8)) ||
		   (arg_is(op_pos(op), ARG_NUM(0)) && arg_is(op_len(op), ARG_NUM(16)));
}

PASS_COUNT_OPS(qemu_partial_register_writes, "qemu-partial-register-writes",
			   "QEMU-60", match);
