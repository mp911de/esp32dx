#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_pure(op) && !op_is(op, IR_OP_LOAD)) {
		return 0;
	}
	const IrArg* dest = op_dest(op);
	if (!is_temp(dest)) {
		return 0;
	}
	int use = next_reader(block, j, dest);
	if (use < 0 || !op_is(&block->op[use], IR_OP_MOV) ||
		!is_single_use(block, j, use) || !stays_in_insn(block, use, j)) {
		return 0;
	}
	const IrArg* to = op_dest(&block->op[use]);
	if (same_arg(to, dest) ||
		(dest->wide) != (op_width(&block->op[use]) == 64)) {
		return 0;
	}
	if (!unwritten_through_plain(block, j, use, to) ||
		count_reads(block, to, j + 1, use)) {
		return 0;
	}
	if (!replace_dest(ir, block, j, to)) {
		return -1;
	}
	op_remove(block, use);
	return 1;
}

PASS_CHANGE_OPS(bochs_move_elimination, "bochs-move-elimination", "BOCHS-09",
				rewrite, RESUME_SAME);
