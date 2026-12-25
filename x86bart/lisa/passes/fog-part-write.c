#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	return op_is(op, IR_OP_DEPOSIT) && is_reg(op_dest(op)) &&
		   same_arg(op_dest(op), op_src(op));
}

PASS_COUNT_OPS(fog_part_write, "fog-part-write", "FOG-36", match);
