#include <stdlib.h>

#include "../pass.h"

static bool is_field_extract(const IrOp* op, int* pos, int* len) {
	*pos = 0;
	*len = op_is(op, IR_OP_ZEXT8) ? 8 : 16;
	if (op_width(op) != 32) {
		return false;
	}
	if (op_is(op, IR_OP_ZEXT8) || op_is(op, IR_OP_ZEXT16)) {
		return true;
	}
	if (!op_is(op, IR_OP_EXTRACT)) {
		return false;
	}
	*pos = (int)op_pos(op)->value;
	*len = (int)op_len(op)->value;
	return true;
}

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_AND) || op_width(op) != 32 ||
		!equals(op_src2(op), 1)) {
		return CHANGE_NONE;
	}
	const IrArg* reg = op_src(op);
	int read = at, pos = 0, len = 0, p = 0, n = 0;
	if (is_temp(reg)) {
		read = find_writer_through_plain(block, at, reg);
		if (read < 0 || !is_field_extract(&block->op[read], &pos, &len) ||
			!has_no_other_reader(block, read, at)) {
			return CHANGE_NONE;
		}
		reg = op_src(&block->op[read]);
	}
	int store = is_reg(reg) ? find_writer_through_plain(block, read, reg) : -1;
	if (store < 0 || !get_written_bits(&block->op[store], &p, &n) || p != pos ||
		(len && n != len)) {
		return CHANGE_NONE;
	}
	const IrArg* source =
		n == 32 ? op_src(&block->op[store]) : op_src2(&block->op[store]);
	int shift = is_temp(source)
					? find_writer_through_plain(block, store, source)
					: -1,
		wide = -1;
	uint64_t count = 0;
	if (shift < 0 || !op_is(&block->op[shift], IR_OP_SHR) ||
		op_width(&block->op[shift]) != 32) {
		return CHANGE_NONE;
	}
	if (!is_const(op_src2(&block->op[shift]), &count) || !count ||
		count >= (uint64_t)n) {
		return CHANGE_NONE;
	}
	const IrArg* from = op_src(&block->op[shift]);
	if (n < 32) {
		wide =
			is_temp(from) ? find_writer_through_plain(block, shift, from) : -1;
		if (wide < 0 || !is_field_extract(&block->op[wide], &pos, &len) ||
			pos != p || len != n || !has_no_other_reader(block, wide, shift)) {
			return CHANGE_NONE;
		}
		from = op_src(&block->op[wide]);
	}
	if (!is_reg(from) ||
		!unwritten_through_plain_except(block, wide < 0 ? shift : wide, at,
										store, -1, from)) {
		return CHANGE_NONE;
	}
	if (!has_no_other_reader(block, shift, store) ||
		!written_bits_are_dead(block, store, read)) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, at,
					OP(IR_OP_EXTRACT, ARG_NUM(32), *op_dest(op), *from,
					   ARG_NUM(p + (int)count), ARG_NUM(1)))) {
		return CHANGE_FAILED;
	}
	if (read != at) {
		op_remove(block, read);
	}
	op_remove(block, store);
	op_remove(block, shift);
	if (wide >= 0) {
		op_remove(block, wide);
	}
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(idiom_single_bit, "idiom-single-bit", "IDIOM-08", rewrite,
				RESUME_START);
