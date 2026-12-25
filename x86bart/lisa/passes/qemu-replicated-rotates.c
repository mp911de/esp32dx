#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_ROTL) && !op_is(op, IR_OP_ROTR)) {
		return false;
	}
	int def = find_writer_through_plain(block, at, op_src(op));
	if (def < 0) {
		return false;
	}
	const IrOp* from = &block->op[def];
	if (op_is(from, IR_OP_MUL)) {
		return equals(op_src2(from), 0x1010101);
	}
	return op_is(from, IR_OP_DEPOSIT) &&
		   same_arg(op_src(from), op_src2(from)) &&
		   arg_is(op_pos(from), ARG_NUM(16)) &&
		   arg_is(op_len(from), ARG_NUM(16));
}

PASS_COUNT_OPS(qemu_replicated_rotates, "qemu-replicated-rotates", "QEMU-50",
			   match);
