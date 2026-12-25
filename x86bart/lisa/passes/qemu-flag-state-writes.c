#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrArg* dest = op_dest(&block->op[at]);
	return dest && is_flag_reg(dest);
}

PASS_COUNT_OPS(qemu_flag_state_writes, "qemu-flag-state-writes", "QEMU-01",
			   match);
