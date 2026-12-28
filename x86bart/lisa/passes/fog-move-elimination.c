#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_MOV) || !is_temp(op_dest(op)) ||
		(!is_temp_or_reg(op_src(op)))) {
		return CHANGE_NONE;
	}
	const IrArg *copy = op_dest(op), *source = op_src(op);
	int use = next_reader(block, j, copy);
	if (use < 0 || !is_only_use_on_straight_path(block, j, use) ||
		!unwritten_through_plain(block, j, use, source)) {
		return CHANGE_NONE;
	}
	if (op_dest_is(&block->op[use], copy)) {
		return CHANGE_NONE;
	}
	if (!op_substitute(ir, block, use, copy, source)) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(fog_move_elimination, "fog-move-elimination", "FOG-25", rewrite,
				RESUME_SAME);
