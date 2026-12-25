#include "../pass.h"

static bool writes_flag_reg(const IrOp* op) {
	const IrArg* dest = op_pure(op) ? op_dest(op) : NULL;
	return dest && (is_flag_reg(dest) || arg_is(dest, ARG_REG(IR_CC_OP)));
}

PASS_CHANGE_DEAD_WRITES(bochs_dead_flags, "bochs-dead-flags", "BOCHS-02",
						writes_flag_reg);
