#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	int use = next_real(block, at);
	if (!op_is(op, IR_OP_SETCOND) || use < 0) {
		return CHANGE_NONE;
	}
	const IrOp* flip = &block->op[use];
	if (!op_is(flip, IR_OP_XOR) || op_width(flip) != 32 ||
		!same_arg(op_src(flip), op_dest(op)) || !equals(op_src2(flip), 1)) {
		return CHANGE_NONE;
	}
	if (!is_only_use_on_straight_path(block, at, use) ||
		!stays_in_insn(block, use, at)) {
		return CHANGE_NONE;
	}
	if (!op_replace(
			ir, block, at,
			OP(IR_OP_SETCOND, *op_width_arg(op), *cond_inverse(op_cond(op)),
			   *op_dest(flip), *op_src(op), *op_src2(op)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, use);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(qemu_invert_cond, "qemu-invert-cond", "QEMU-34", rewrite,
				RESUME_START);
