#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_SHL) && !op_is(op, IR_OP_SHR)) {
		return false;
	}
	int def = find_writer_through_plain(block, at, op_src(op));
	if (def < 0 || !op_is(&block->op[def], IR_OP_DEPOSIT)) {
		return false;
	}
	const IrOp* from = &block->op[def];
	return !same_arg(op_src(from), op_src2(from)) &&
		   arg_is(op_pos(from), ARG_NUM(16)) &&
		   arg_is(op_len(from), ARG_NUM(16));
}

PASS_COUNT_OPS(qemu_concat_shifts, "qemu-concat-shifts", "QEMU-55", match);
