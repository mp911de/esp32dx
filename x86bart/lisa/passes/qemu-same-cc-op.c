#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t now = 0, then = 0;
	if (!op_is(op, IR_OP_MOV) || !arg_is(op_dest(op), ARG_REG(IR_CC_OP)) ||
		!is_const(op_src(op), &now)) {
		return false;
	}
	int def = find_writer_through_plain(block, at, &ir_regs[IR_CC_OP]);
	return def >= 0 && op_is(&block->op[def], IR_OP_MOV) &&
		   is_const(op_src(&block->op[def]), &then) && now == then;
}

PASS_COUNT_OPS(qemu_same_cc_op, "qemu-same-cc-op", "QEMU-07", match);
