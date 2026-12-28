#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	static const IrArg zero = {.kind = IR_ARG_CONST};
	const IrArg* in[3] = {op_cc_dst(op), op_cc_src(op), op_cc_src2(op)};
	uint64_t cc_op = 0, v = 0;
	if ((!op_is(op, IR_OP_FLAGS_ALL) && !op_is(op, IR_OP_FLAGS_C)) ||
		!is_const(op_cc_op(op), &cc_op)) {
		return CHANGE_NONE;
	}
	bool any = false;
	for (int i = 0; i < 3; i++) {
		if (live_flag_operands(cc_op) & FLAG_OPERAND_DST << i ||
			(is_const(in[i], &v) && !v)) {
			continue;
		}
		in[i] = &zero;
		any = true;
	}
	if (!any) {
		return CHANGE_NONE;
	}
	IrOpcode name =
		op_is(op, IR_OP_FLAGS_ALL) ? IR_OP_FLAGS_ALL : IR_OP_FLAGS_C;
	return op_replace(
			   ir, block, at,
			   OP(name, *op_dest(op), *in[0], *in[1], *in[2], *op_cc_op(op)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_zero_unread_flag_operands,
				"qemu-zero-unread-flag-operands", "QEMU-14", rewrite,
				RESUME_START);
