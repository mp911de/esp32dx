#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	static const IrArg zero = {.kind = IR_ARG_CONST};
	const IrArg* in[3] = {op_cc_dst(op), op_cc_src(op), op_cc_src2(op)};
	uint64_t cc_op = 0, v = 0;
	if ((!op_is(op, IR_OP_FLAGS_ALL) && !op_is(op, IR_OP_FLAGS_C)) ||
		!is_const(op_cc_op(op), &cc_op)) {
		return 0;
	}
	bool any = false;
	for (int i = 0; i < 3; i++) {
		if (live_flag_operands(cc_op) & 1 << i || (is_const(in[i], &v) && !v)) {
			continue;
		}
		in[i] = &zero;
		any = true;
	}
	if (!any) {
		return 0;
	}
	IrCode name = op_is(op, IR_OP_FLAGS_ALL) ? IR_OP_FLAGS_ALL : IR_OP_FLAGS_C;
	return op_replace(
			   ir, block, at,
			   OP(name, *op_dest(op), *in[0], *in[1], *in[2], *op_cc_op(op)))
			   ? 1
			   : -1;
}

PASS_CHANGE_OPS(qemu_live_flag_operands, "qemu-live-flag-operands", "QEMU-14",
				rewrite, RESUME_START);
