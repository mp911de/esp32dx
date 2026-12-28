#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_ADD)) {
		return CHANGE_NONE;
	}
	for (int side = 0; side < 2; side++) {
		const IrArg *dest = op_side(op, side), *value = op_other(op, side);
		int def = find_writer_through_plain(block, at, dest);
		if (def < 0 || !op_is(&block->op[def], IR_OP_SUB) ||
			!same_arg(op_width_arg(&block->op[def]), op_width_arg(op))) {
			continue;
		}
		const IrArg* a = op_src(&block->op[def]);
		if (!same_arg(op_src2(&block->op[def]), value) || same_arg(a, dest) ||
			same_arg(value, dest) ||
			!unwritten_through_plain(block, def, at, a) ||
			!unwritten_through_plain(block, def, at, value)) {
			continue;
		}
		return op_replace(ir, block, at,
						  OP(IR_OP_MOV, *op_width_arg(op), *op_dest(op), *a))
				   ? CHANGE_DONE
				   : CHANGE_FAILED;
	}
	return CHANGE_NONE;
}

PASS_CHANGE_OPS(qemu_undo_sub, "qemu-undo-sub", "QEMU-45", rewrite,
				RESUME_START);
