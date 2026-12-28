#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	uint64_t cc_op = 0;
	if ((!op_is(op, IR_OP_FLAGS_ALL) && !op_is(op, IR_OP_FLAGS_C)) ||
		!arg_is(op_cc_op(op), ARG_REG(IR_CC_OP))) {
		return CHANGE_NONE;
	}
	int def = find_writer_through_plain(block, at, &ir_regs[IR_CC_OP]);
	if (def < 0 || !op_is(&block->op[def], IR_OP_MOV) ||
		!is_const(op_src(&block->op[def]), &cc_op)) {
		return CHANGE_NONE;
	}
	return op_replace(ir, block, at,
					  OP(op->code, *op_dest(op), *op_cc_dst(op), *op_cc_src(op),
						 *op_cc_src2(op), *op_src(&block->op[def])))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_known_cc_op, "qemu-known-cc-op", "QEMU-02", rewrite,
				RESUME_START);
