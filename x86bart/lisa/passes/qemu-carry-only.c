#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	int use = next_real(block, at);
	if (!op_is(op, IR_OP_FLAGS_ALL) || use < 0) {
		return CHANGE_NONE;
	}
	const IrOp* mask = &block->op[use];
	if (!op_is(mask, IR_OP_AND) || op_width(mask) != 32 ||
		!same_arg(op_src(mask), op_dest(op)) || !equals(op_src2(mask), 1)) {
		return CHANGE_NONE;
	}
	if (!is_only_use_on_straight_path(block, at, use) ||
		!stays_in_insn(block, use, at)) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, at,
					OP(IR_OP_FLAGS_C, *op_dest(mask), *op_cc_dst(op),
					   *op_cc_src(op), *op_cc_src2(op), *op_cc_op(op)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, use);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(qemu_carry_only, "qemu-carry-only", "QEMU-25", rewrite,
				RESUME_START);
