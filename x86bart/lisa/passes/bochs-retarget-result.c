#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_pure(op) && !op_is(op, IR_OP_LOAD)) {
		return CHANGE_NONE;
	}
	const IrArg* dest = op_dest(op);
	if (!is_temp(dest)) {
		return CHANGE_NONE;
	}
	int use = next_reader(block, j, dest);
	if (use < 0 || !op_is(&block->op[use], IR_OP_MOV) ||
		!is_only_use_on_straight_path(block, j, use) ||
		!stays_in_insn(block, use, j)) {
		return CHANGE_NONE;
	}
	const IrArg* to = op_dest(&block->op[use]);
	if (same_arg(to, dest) ||
		(dest->wide) != (op_width(&block->op[use]) == 64)) {
		return CHANGE_NONE;
	}
	if (!unwritten_through_plain(block, j, use, to) ||
		count_readers(block, to, j + 1, use)) {
		return CHANGE_NONE;
	}
	if (!replace_dest(ir, block, j, to)) {
		return CHANGE_FAILED;
	}
	op_remove(block, use);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(bochs_retarget_result, "bochs-retarget-result", "BOCHS-09",
				rewrite, RESUME_SAME);
