#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_BRCOND) || op_width(op) != 32 ||
		!equals(op_src2(op), 0)) {
		return CHANGE_NONE;
	}
	bool set = arg_is(op_cond(op), ARG_COND(IR_NE));
	if (!set && !arg_is(op_cond(op), ARG_COND(IR_EQ))) {
		return CHANGE_NONE;
	}
	int bit = find_writer_through_plain(block, at, op_src(op)),
		temp = bit < 0 ? -1 : first_free_temp(block, 2);
	if (temp < 0) {
		return CHANGE_NONE;
	}
	const IrOp* mask = &block->op[bit];
	if (!op_is(mask, IR_OP_AND) || op_width(mask) != 32) {
		return CHANGE_NONE;
	}
	bool equal = equals(op_src2(mask), 0xc0);
	if ((!equal && !equals(op_src2(mask), 0x80)) ||
		!is_only_use_on_straight_path(block, bit, at)) {
		return CHANGE_NONE;
	}
	int mix = find_writer_through_plain(block, bit, op_src(mask));
	if (mix < 0 || !op_is(&block->op[mix], IR_OP_XOR) ||
		op_width(&block->op[mix]) != 32) {
		return CHANGE_NONE;
	}
	for (int side = 0; side < 2; side++) {
		const IrArg* word = op_other(&block->op[mix], side);
		int shift = find_writer_through_plain(block, mix,
											  op_side(&block->op[mix], side));
		if (shift < 0 || !op_is(&block->op[shift], IR_OP_SHR) ||
			op_width(&block->op[shift]) != 32) {
			continue;
		}
		if (!same_arg(op_src(&block->op[shift]), word) ||
			!equals(op_src2(&block->op[shift]), 4)) {
			continue;
		}
		int def = find_writer_through_plain(block, mix, word);
		if (def < 0 || def >= shift ||
			!op_is(&block->op[def], IR_OP_FLAGS_ALL) ||
			!is_const(op_cc_op(&block->op[def]), &cc_op)) {
			continue;
		}
		if (cc_op < CC_OP_SUBB || cc_op > CC_OP_SUBL) {
			continue;
		}
		const IrArg dest = *op_cc_dst(&block->op[def]),
					value = *op_cc_src(&block->op[def]);
		static const IrOpcode ext[] = {IR_OP_SEXT8, IR_OP_SEXT16, IR_OP_MOV};
		int size = (int)cc_op - CC_OP_SUBB;
		const IrArg cond =
			ARG_COND(set ? (equal ? IR_LE : IR_LT) : (equal ? IR_GT : IR_GE));
		bool lone = is_only_use_on_straight_path(block, mix, bit),
			 alone = lone && is_only_use_on_straight_path(block, shift, mix);
		bool done =
			op_replace(ir, block, at,
					   OP(IR_OP_BRCOND, ARG_NUM(32), cond, ARG_TEMP(temp, 0),
						  ARG_TEMP(temp + 1, 0), *op_target(op)));
		op_remove(block, bit);
		if (lone) {
			op_remove(block, mix);
		}
		if (alone) {
			op_remove(block, shift);
		}
		done = done && op_insert(ir, block, def,
								 OP(ext[size], ARG_NUM(32),
									ARG_TEMP(temp + 1, 0), value));
		if (size < 2) {
			done = done && op_insert(ir, block, def,
									 OP(ext[size], ARG_NUM(32),
										ARG_TEMP(temp, 0), ARG_TEMP(temp, 0)));
		}
		return done && op_insert(ir, block, def,
								 OP(IR_OP_ADD, ARG_NUM(32), ARG_TEMP(temp, 0),
									dest, value))
				   ? CHANGE_DONE
				   : CHANGE_FAILED;
	}
	return CHANGE_NONE;
}

PASS_CHANGE_OPS(qemu_signed_less_branch, "qemu-signed-less-branch", "QEMU-31",
				rewrite, RESUME_START);
