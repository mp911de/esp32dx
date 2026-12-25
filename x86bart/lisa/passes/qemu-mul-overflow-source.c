#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_SUB) || !arg_is(op_dest(op), ARG_REG(IR_CC_SRC))) {
		return false;
	}
	int def = find_writer_through_plain(block, at, op_src2(op));
	if (def < 0 || (!op_is(&block->op[def], IR_OP_SEXT8) &&
					!op_is(&block->op[def], IR_OP_SEXT16))) {
		return false;
	}
	return same_arg(op_src(&block->op[def]), op_src(op));
}

PASS_COUNT_OPS(qemu_mul_overflow_source, "qemu-mul-overflow-source", "QEMU-57",
			   match);
