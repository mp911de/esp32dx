#include <stdlib.h>

#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_ADD) || op_width(op) != 32) {
		return CHANGE_NONE;
	}
	int fused = first_free_temp(block, 1);
	if (fused < 0) {
		return CHANGE_NONE;
	}
	for (int side = 0; side < 2; side++) {
		const IrArg *index = op_side(op, side), *base = op_other(op, side);
		int store = is_reg(index) ? find_writer_through_plain(block, at, index)
								  : -1,
			pos = 0, len = 0;
		uint64_t count = 0;
		if (store < 0 || same_arg(index, base) ||
			!get_written_bits(&block->op[store], &pos, &len) || pos) {
			continue;
		}
		const IrArg* source =
			len == 32 ? op_src(&block->op[store]) : op_src2(&block->op[store]);
		int shift = is_temp(source)
						? find_writer_through_plain(block, store, source)
						: -1;
		if (shift < 0 || !op_is(&block->op[shift], IR_OP_SHL) ||
			op_width(&block->op[shift]) != 32) {
			continue;
		}
		const IrArg* from = op_src(&block->op[shift]);
		if (!is_const(op_src2(&block->op[shift]), &count) || !count ||
			count > 31) {
			continue;
		}
		if (is_immediate(from) || same_arg(from, source) ||
			!unwritten_through_plain_except(block, shift, at, store, -1,
											from)) {
			continue;
		}
		if (!has_no_other_reader(block, shift, store) ||
			!written_bits_are_dead(block, store, at) ||
			!readers_use_low_bits(block, at, len)) {
			continue;
		}
		bool done = op_replace(ir, block, at,
							   OP(IR_OP_ADD, ARG_NUM(32), *op_dest(op),
								  ARG_TEMP(fused, 0), *base));
		done = done && op_insert(ir, block, at,
								 OP(IR_OP_SHL, ARG_NUM(32), ARG_TEMP(fused, 0),
									*from, ARG_CONST((unsigned)count)));
		op_remove(block, store);
		op_remove(block, shift);
		return done ? CHANGE_DONE : CHANGE_FAILED;
	}
	return CHANGE_NONE;
}

PASS_CHANGE_OPS(idiom_shift_add, "idiom-shift-add", "IDIOM-06", rewrite,
				RESUME_START);
