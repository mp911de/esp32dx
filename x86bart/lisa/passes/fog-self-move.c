#include "../pass.h"

static bool is_self_move(const IrOp* op) {
	if (op_is(op, IR_OP_MOV)) {
		return same_arg(op_dest(op), op_src(op));
	}
	return op_is(op, IR_OP_DEPOSIT) && same_arg(op_dest(op), op_src(op)) &&
		   same_arg(op_src(op), op_src2(op)) && arg_is(op_pos(op), ARG_NUM(0));
}

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return is_self_move(op);
}

PASS_COUNT_OPS(fog_self_move, "fog-self-move", "FOG-28", match);
