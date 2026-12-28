#include "../pass.h"

static int find_partial_write(const IrBlock* block, int at, const IrArg* reg) {
	while (++at < block->nop) {
		const IrOp* op = &block->op[at];
		if (!op_reads(op, reg)) {
			continue;
		}
		if (!op_is(op, IR_OP_DEPOSIT) || op_width(op) != 32 ||
			!same_arg(op_dest(op), reg) || !same_arg(op_src(op), reg)) {
			return -1;
		}
		if (!is_plain_operand(op_src2(op)) || same_arg(op_src2(op), reg) ||
			!arg_is(op_pos(op), ARG_NUM(0))) {
			return -1;
		}
		return arg_is(op_len(op), ARG_NUM(8)) || arg_is(op_len(op), ARG_NUM(16))
				   ? at
				   : -1;
	}
	return -1;
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t zero = 0;
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_MOV) || op_width(op) != 32 ||
		!is_const(op_src(op), &zero) || zero) {
		return CHANGE_NONE;
	}
	const IrArg* reg = op_dest(op);
	int at = find_partial_write(block, j, reg);
	if (at < 0 || !unwritten_through_plain(block, j, at, reg)) {
		return CHANGE_NONE;
	}
	const IrOp* part = &block->op[at];
	if (!op_replace(ir, block, at,
					OP(op_len(part)->value == 8 ? IR_OP_ZEXT8 : IR_OP_ZEXT16,
					   ARG_NUM(32), *op_dest(part), *op_src2(part)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(fog_zero_then_part, "fog-zero-then-part", "FOG-35", rewrite,
				RESUME_SAME);
