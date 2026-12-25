#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	const IrArg* dest = op_dest(op);
	int use = next_real(block, at);
	if (!op_pure(op) || !dest || !is_temp(dest) || dest->wide || use < 0) {
		return 0;
	}
	const IrOp* copy = &block->op[use];
	if (!op_is(copy, IR_OP_MOV) || op_width(copy) != 32 ||
		!arg_is(op_dest(copy), ARG_REG(IR_CC_DST)) ||
		!same_arg(op_src(copy), dest)) {
		return 0;
	}
	if (!is_single_use(block, at, use) || !stays_in_insn(block, use, at)) {
		return 0;
	}
	if (!replace_dest(ir, block, at, &ir_regs[IR_CC_DST])) {
		return -1;
	}
	op_remove(block, use);
	return 1;
}

PASS_CHANGE_OPS(qemu_direct_flag_result, "qemu-direct-flag-result", "QEMU-10",
				rewrite, RESUME_START);
