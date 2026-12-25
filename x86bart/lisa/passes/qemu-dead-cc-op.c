#include "../pass.h"

static bool writes_cc_op(const IrOp* op) {
	return op_pure(op) && arg_is(op_dest(op), ARG_REG(IR_CC_OP));
}

PASS_CHANGE_DEAD_WRITES(qemu_dead_cc_op, "qemu-dead-cc-op", "QEMU-05",
						writes_cc_op);
