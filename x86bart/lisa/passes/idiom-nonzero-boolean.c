#include <stdlib.h>

#include "../pass.h"

static bool value_is_flag_result(const IrBlock* block, int at,
								 const IrArg* value) {
	int def = is_temp(value) ? find_writer_through_plain(block, at, value) : -1;
	if (def >= 0 && op_width(&block->op[def]) == 32 &&
		(op_is(&block->op[def], IR_OP_ZEXT8) ||
		 op_is(&block->op[def], IR_OP_ZEXT16))) {
		value = op_src(&block->op[def]);
		at = def;
	}
	def = arg_is(value, ARG_REG(IR_CC_DST))
			  ? find_writer_through_plain(block, at, value)
			  : -1;
	return def >= 0 && op_is(&block->op[def], IR_OP_MOV) &&
		   op_width(&block->op[def]) == 32;
}

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	int pos = 0, len = 0, size = 0, low = 0, temp = first_free_temp(block, 1);
	if (!op_is(op, IR_OP_SETCOND) || op_width(op) != 32 ||
		!arg_is(op_cond(op), ARG_COND(IR_NE)) || !is_temp(op_dest(op)) ||
		temp < 0) {
		return CHANGE_NONE;
	}
	if (!equals(op_src2(op), 0) ||
		!value_is_flag_result(block, at, op_src(op))) {
		return CHANGE_NONE;
	}
	int set = find_reader_through_plain(block, at, op_dest(op));
	if (set < 0 || !op_is(&block->op[set], IR_OP_DEPOSIT) ||
		!get_written_bits(&block->op[set], &pos, &len) || len != 8 ||
		!has_no_other_reader(block, at, set)) {
		return CHANGE_NONE;
	}
	const IrArg* reg = op_dest(&block->op[set]);
	int wide = find_zero_extend_of(block, set, reg, pos);
	if (wide < 0) {
		return CHANGE_NONE;
	}
	int out = find_reader_through_plain(block, wide, op_dest(&block->op[wide]));
	if (out < 0 || !get_written_bits(&block->op[out], &low, &size) || low ||
		size < 16 || !has_no_other_reader(block, wide, out)) {
		return CHANGE_NONE;
	}
	const IrArg *dest = op_dest(&block->op[out]), *left = op_src(op),
				*right = op_src2(op),
				*left_flags = flag_source(block, at, left),
				*right_flags = flag_source(block, at, right);
	for (int side = 0; side < 2; side++) {
		int def = is_temp(op_side(op, side))
					  ? find_writer_through_plain(block, at, op_side(op, side))
					  : -1;
		if (def < 0 || op_width(&block->op[def]) != 32 ||
			(!op_is(&block->op[def], IR_OP_ZEXT8) &&
			 !op_is(&block->op[def], IR_OP_ZEXT16))) {
			continue;
		}
		const IrArg* from = flag_source(block, def, op_src(&block->op[def]));
		if (!op_replace(ir, block, def,
						OP(block->op[def].code, ARG_NUM(32),
						   *op_dest(&block->op[def]), *from))) {
			return CHANGE_FAILED;
		}
	}
	bool gone = written_bits_are_dead(block, set, wide), done = false;
	if (gone && size == 32) {
		const IrArg *left_value = unwritten_through_plain_except(
									  block, at, out, set, wide, left_flags)
									  ? left_flags
									  : left,
					*right_value = unwritten_through_plain_except(
									   block, at, out, set, wide, right_flags)
									   ? right_flags
									   : right;
		if (unwritten_through_plain_except(block, at, out, set, wide,
										   left_value) &&
			unwritten_through_plain_except(block, at, out, set, wide,
										   right_value)) {
			done = op_replace(ir, block, out,
							  OP(IR_OP_SETCOND, ARG_NUM(32), ARG_COND(IR_NE),
								 *dest, *left_value, *right_value));
			op_remove(block, wide);
			op_remove(block, set);
			op_remove(block, at);
			return done ? CHANGE_DONE : CHANGE_FAILED;
		}
	}
	done = op_replace(ir, block, at,
					  OP(IR_OP_SETCOND, ARG_NUM(32), ARG_COND(IR_NE),
						 ARG_TEMP(temp, 0), *left_flags, *right_flags));
	if (size == 32) {
		done = done &&
			   op_replace(ir, block, out,
						  OP(IR_OP_MOV, ARG_NUM(32), *dest, ARG_TEMP(temp, 0)));
	} else {
		done = done &&
			   op_replace(ir, block, out,
						  OP(IR_OP_DEPOSIT, ARG_NUM(32), *dest, *dest,
							 ARG_TEMP(temp, 0), ARG_NUM(0), ARG_NUM(size)));
	}
	if (!gone) {
		done =
			done && op_replace(ir, block, set,
							   OP(IR_OP_DEPOSIT, ARG_NUM(32), *reg, *reg,
								  ARG_TEMP(temp, 0), ARG_NUM(pos), ARG_NUM(8)));
	}
	op_remove(block, wide);
	if (gone) {
		op_remove(block, set);
	}
	return done ? CHANGE_DONE : CHANGE_FAILED;
}

PASS_CHANGE_OPS(idiom_nonzero_boolean, "idiom-nonzero-boolean", "IDIOM-03",
				rewrite, RESUME_START);
