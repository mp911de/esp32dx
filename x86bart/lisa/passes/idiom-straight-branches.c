#include "../pass.h"

static bool is_mark(const IrOp* op) {
	return op_is(op, IR_OP_LABEL) || op_is(op, IR_OP_INSN);
}

static bool reaches(const IrBlock* block, int at, const IrArg* label) {
	for (; at < block->nop && op_is(&block->op[at], IR_OP_LABEL); at++) {
		if (same_arg(op_label(&block->op[at]), label)) {
			return true;
		}
	}
	return false;
}

static bool is_used(const IrBlock* block, const IrArg* label) {
	for (int at = 0; at < block->nop; at++) {
		if (op_is_branch(&block->op[at]) &&
			same_arg(op_target(&block->op[at]), label)) {
			return true;
		}
	}
	return false;
}

static int retarget_past_branch(IrBlock* block, int at) {
	IrOp* op = &block->op[at];
	int to = find_label(block, op_target(op));
	if (to <= at) {
		return 0;
	}
	while (op_is(&block->op[to], IR_OP_LABEL) && to + 1 < block->nop) {
		to++;
	}
	if (!op_is(&block->op[to], IR_OP_BR) ||
		same_arg(op_target(&block->op[to]), op_target(op))) {
		return 0;
	}
	op->args[op->n - 1] = *op_target(&block->op[to]);
	return 1;
}

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (op_is(op, IR_OP_LABEL)) {
		if (is_used(block, op_label(op))) {
			return 0;
		}
		op_remove(block, at);
		return 1;
	}
	if (at && !is_mark(op) && op_ends_flow(&block->op[at - 1])) {
		op_remove(block, at);
		return 1;
	}
	if (!op_is_branch(op)) {
		return 0;
	}
	if (reaches(block, at + 1, op_target(op))) {
		op_remove(block, at);
		return 1;
	}
	if (retarget_past_branch(block, at)) {
		return 1;
	}
	if (op_is(op, IR_OP_BRCOND) && at + 1 < block->nop &&
		op_is(&block->op[at + 1], IR_OP_BR) &&
		reaches(block, at + 2, op_target(op))) {
		IrOp turned = *op;
		turned.args[1] = *cond_inverse(op_cond(op));
		turned.args[4] = *op_target(&block->op[at + 1]);
		op_remove(block, at + 1);
		return op_replace(ir, block, at, turned) ? 1 : -1;
	}
	return 0;
}

PASS_CHANGE_OPS(idiom_straight_branches, "idiom-straight-branches", "IDIOM-12",
				rewrite, RESUME_START);
