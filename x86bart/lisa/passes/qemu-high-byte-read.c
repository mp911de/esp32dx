#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	int use = next_real(block, at);
	if (!op_is(op, IR_OP_SHR) || op_width(op) != 32 || use < 0 ||
		!equals(op_src2(op), 8)) {
		return CHANGE_NONE;
	}
	const IrOp* low = &block->op[use];
	if (!op_is(low, IR_OP_ZEXT8) &&
		!(op_is(low, IR_OP_AND) && equals(op_src2(low), 0xff))) {
		return CHANGE_NONE;
	}
	if (op_width(low) != 32 || !same_arg(op_src(low), op_dest(op)) ||
		!is_only_use_on_straight_path(block, at, use) ||
		!stays_in_insn(block, use, at)) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, at,
					OP(IR_OP_EXTRACT, ARG_NUM(32), *op_dest(low), *op_src(op),
					   ARG_NUM(8), ARG_NUM(8)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, use);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(qemu_high_byte_read, "qemu-high-byte-read", "QEMU-59", rewrite,
				RESUME_START);
