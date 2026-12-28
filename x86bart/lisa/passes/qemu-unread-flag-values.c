#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	static const IrArg regs[] = {{IR_CC_DST, IR_ARG_REG, 0},
								 {IR_CC_SRC, IR_ARG_REG, 0},
								 {IR_CC_SRC2, IR_ARG_REG, 0}};
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_MOV) || !arg_is(op_dest(op), ARG_REG(IR_CC_OP)) ||
		!is_const(op_src(op), &cc_op)) {
		return false;
	}
	for (int i = 0; i < 3; i++) {
		int def = find_writer_through_plain(block, at, &regs[i]);
		if (!(live_flag_operands(cc_op) & FLAG_OPERAND_DST << i) && def >= 0 &&
			!count_readers(block, &regs[i], def + 1, at)) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(qemu_unread_flag_values, "qemu-unread-flag-values", "QEMU-03",
			   match);
