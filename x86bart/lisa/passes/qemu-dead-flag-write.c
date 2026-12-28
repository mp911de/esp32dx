#include "../pass.h"

static bool writes_flag_operand(const IrOp* op) {
	const IrArg* dest = op_has_no_side_effects(op) ? op_dest(op) : NULL;
	return dest && is_flag_reg(dest);
}

PASS_CHANGE_DEAD_WRITES(qemu_dead_flag_write, "qemu-dead-flag-write", "QEMU-04",
						writes_flag_operand);
