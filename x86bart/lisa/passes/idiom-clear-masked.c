#include <stdlib.h>

#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_AND) || op_width(op) != 32) {
		return CHANGE_NONE;
	}
	for (int side = 0; side < 2; side++) {
		const IrArg *mask = op_side(op, side), *other = op_other(op, side);
		int store =
				is_reg(mask) ? find_writer_through_plain(block, at, mask) : -1,
			pos = 0, len = 0;
		if (store < 0 || same_arg(mask, other) ||
			!get_written_bits(&block->op[store], &pos, &len) || pos) {
			continue;
		}
		const IrArg* source =
			len == 32 ? op_src(&block->op[store]) : op_src2(&block->op[store]);
		int invert = is_temp(source)
						 ? find_writer_through_plain(block, store, source)
						 : -1;
		if (invert < 0 || !op_is(&block->op[invert], IR_OP_NOT) ||
			op_width(&block->op[invert]) != 32) {
			continue;
		}
		const IrArg* from = op_src(&block->op[invert]);
		if (is_immediate(from) || same_arg(from, source) ||
			!unwritten_through_plain_except(block, invert, at, store, -1,
											from)) {
			continue;
		}
		if (!has_no_other_reader(block, invert, store) ||
			!written_bits_are_dead(block, store, at) ||
			!readers_use_low_bits(block, at, len)) {
			continue;
		}
		if (!op_replace(
				ir, block, at,
				OP(IR_OP_ANDC, ARG_NUM(32), *op_dest(op), *other, *from))) {
			return CHANGE_FAILED;
		}
		op_remove(block, store);
		op_remove(block, invert);
		return CHANGE_DONE;
	}
	return CHANGE_NONE;
}

PASS_CHANGE_OPS(idiom_clear_masked, "idiom-clear-masked", "IDIOM-05", rewrite,
				RESUME_START);
