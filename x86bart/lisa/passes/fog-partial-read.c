#include "../pass.h"

static const IrArg* partial_write_source(const IrBlock* block, int at) {
	const IrOp* read = &block->op[at];
	int width = op_extend_width(read),
		def = width && op_width(read) == 32
				  ? find_writer_since_label(block, at, op_src(read))
				  : -1;
	if (def < 0) {
		return NULL;
	}
	const IrOp* op = &block->op[def];
	if (!op_is(op, IR_OP_DEPOSIT) || op_width(op) != 32 ||
		!same_arg(op_dest(op), op_src(op)) || !arg_is(op_pos(op), ARG_NUM(0))) {
		return NULL;
	}
	if (!arg_is(op_len(op), ARG_NUM(16)) &&
		!(width == 8 && arg_is(op_len(op), ARG_NUM(8)))) {
		return NULL;
	}
	if ((!is_temp_or_reg(op_src2(op))) || same_arg(op_src2(op), op_dest(op))) {
		return NULL;
	}
	return unwritten_through_plain(block, def, at, op_src2(op)) ? op_src2(op)
																: NULL;
}

static int rewrite(Ir* ir, IrBlock* block) {
	int count = 0;
	for (int j = 0; j < block->nop; j++) {
		const IrArg* value = NULL;
		while ((value = partial_write_source(block, j))) {
			const IrOp* op = &block->op[j];
			if (!op_replace(ir, block, j,
							OP(op->code, ARG_NUM(32), *op_dest(op), *value))) {
				return CHANGE_FAILED;
			}
			count++;
		}
	}
	return count;
}

PASS_CHANGE_BLOCKS(fog_partial_read, "fog-partial-read", "FOG-34", rewrite);
