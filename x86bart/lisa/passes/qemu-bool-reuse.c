#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_SETCOND) || op_width(op) != 32 ||
		!equals(op_src2(op), 0)) {
		return CHANGE_NONE;
	}
	bool set = arg_is(op_cond(op), ARG_COND(IR_NE));
	int def = find_writer_through_plain(block, at, op_src(op));
	if ((!set && !arg_is(op_cond(op), ARG_COND(IR_EQ))) || def < 0) {
		return CHANGE_NONE;
	}
	const IrOp* from = &block->op[def];
	bool one = op_is(from, IR_OP_SETCOND) ||
			   (op_is(from, IR_OP_AND) && equals(op_src2(from), 1)) ||
			   (op_is(from, IR_OP_EXTRACT) && arg_is(op_len(from), ARG_NUM(1)));
	if (!one) {
		return CHANGE_NONE;
	}
	const IrArg *dest = op_dest(op), *source = op_src(op);
	return (set ? op_replace(ir, block, at,
							 OP(IR_OP_MOV, ARG_NUM(32), *dest, *source))
				: op_replace(ir, block, at,
							 OP(IR_OP_XOR, ARG_NUM(32), *dest, *source,
								ARG_CONST(0x1))))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(qemu_bool_reuse, "qemu-bool-reuse", "QEMU-37", rewrite,
				RESUME_START);
