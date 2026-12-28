#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_FLAGS_C) || !is_const(op_cc_op(op), &cc_op) ||
		!(cc_op >= CC_OP_ADDB && cc_op <= CC_OP_ADDL)) {
		return CHANGE_NONE;
	}
	int size = (int)cc_op - CC_OP_ADDB;
	const IrArg dest = *op_cc_dst(op), value = *op_cc_src(op);
	IrOpcode ext = size ? IR_OP_ZEXT16 : IR_OP_ZEXT8;
	if (size == 2) {
		return op_replace(ir, block, at,
						  OP(IR_OP_SETCOND, ARG_NUM(32), ARG_COND(IR_LTU),
							 *op_dest(op), dest, value))
				   ? CHANGE_DONE
				   : CHANGE_FAILED;
	}
	int t = first_free_temp(block, 2);
	if (t < 0) {
		return CHANGE_NONE;
	}
	bool done =
		op_replace(ir, block, at,
				   OP(IR_OP_SETCOND, ARG_NUM(32), ARG_COND(IR_LTU),
					  *op_dest(op), ARG_TEMP(t, 0), ARG_TEMP(t + 1, 0)));
	done = done && op_insert(ir, block, at,
							 OP(ext, ARG_NUM(32), ARG_TEMP(t + 1, 0), value));
	return done && op_insert(ir, block, at,
							 OP(ext, ARG_NUM(32), ARG_TEMP(t, 0), dest))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_carry_add, "qemu-carry-add", "QEMU-17", rewrite,
				RESUME_NEXT);
