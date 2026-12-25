#include "../pass.h"

static unsigned match(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if (!op_is(op, IR_OP_MOV) || !arg_is(op_dest(op), ARG_REG(IR_CC_OP)) ||
		!is_const(op_src(op), &cc_op) || cc_op < CC_OP_SARB ||
		cc_op > CC_OP_SARL) {
		return false;
	}
	bool carry = false;
	for (int i = at - 1; i >= 0 && !op_is(&block->op[i], IR_OP_INSN); i--) {
		const IrArg* dest = op_dest(&block->op[i]);
		if (dest && arg_is(dest, ARG_REG(IR_CC_DST))) {
			return false;
		}
		carry |= dest && arg_is(dest, ARG_REG(IR_CC_SRC));
	}
	return carry;
}

PASS_COUNT_OPS(qemu_bit_test_carry, "qemu-bit-test-carry", "QEMU-61", match);
