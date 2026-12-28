#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	const IrArg* dest = op_dest(op);
	int use = next_real(block, at);
	if (!op_pure(op) || !dest || !is_temp(dest) || dest->wide || use < 0) {
		return CHANGE_NONE;
	}
	const IrOp* copy = &block->op[use];
	if (!op_is(copy, IR_OP_MOV) || op_width(copy) != 32 ||
		!arg_is(op_dest(copy), ARG_REG(IR_CC_DST)) ||
		!same_arg(op_src(copy), dest)) {
		return CHANGE_NONE;
	}
	if (!is_only_use_on_straight_path(block, at, use) ||
		!stays_in_insn(block, use, at)) {
		return CHANGE_NONE;
	}
	if (!replace_dest(ir, block, at, &ir_regs[IR_CC_DST])) {
		return CHANGE_FAILED;
	}
	op_remove(block, use);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(qemu_direct_flag_result, "qemu-direct-flag-result", "QEMU-10",
				rewrite, RESUME_START);
