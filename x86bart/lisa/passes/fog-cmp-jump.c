#include <string.h>

#include "../pass.h"

static bool value_fits_limit(const IrBlock* block, int at, const IrArg* value,
							 uint64_t limit) {
	uint64_t constant = 0;
	if (is_const(value, &constant)) {
		return constant <= limit;
	}
	if (!is_temp(value)) {
		return false;
	}
	for (int i = at - 1; i >= 0; i--) {
		const IrOp* op = &block->op[i];
		if (op_is(op, IR_OP_LABEL)) {
			return false;
		}
		const IrArg* dest = op_dest(op);
		if (!dest || !same_arg(dest, value)) {
			continue;
		}
		if (!straight_between(block, i, at)) {
			return false;
		}
		if (op_is(op, IR_OP_LOAD)) {
			return arg_is(op_size_arg(op), ARG_LOAD(IR_8U)) ||
				   (limit == 0xffff &&
					arg_is(op_size_arg(op), ARG_LOAD(IR_16U)));
		}
		return op_is(op, IR_OP_ZEXT8) ||
			   (limit == 0xffff && op_is(op, IR_OP_ZEXT16));
	}
	return false;
}

static int find_any_branch_in_next_insn(const IrBlock* block, int at) {
	int starts = 0;
	for (int i = at + 1; i < block->nop; i++) {
		if (op_is(&block->op[i], IR_OP_INSN) && ++starts > 1) {
			return -1;
		}
		if (op_is(&block->op[i], IR_OP_BRCOND)) {
			return starts == 1 ? i : -1;
		}
	}
	return -1;
}

static bool compare_is_narrowed(const IrBlock* block, int at, int jump,
								int* widen) {
	const IrOp* cmp = &block->op[at];
	const IrArg* tested = op_src(&block->op[jump]);
	*widen = -1;
	if (arg_is(tested, ARG_REG(IR_CC_DST))) {
		return true;
	}
	for (int i = at + 1; i < jump; i++) {
		const IrOp* op = &block->op[i];
		bool byte = op_is(op, IR_OP_ZEXT8);
		if ((!byte && !op_is(op, IR_OP_ZEXT16)) || op_width(op) != 32 ||
			!same_arg(op_dest(op), tested)) {
			continue;
		}
		if (!arg_is(op_src(op), ARG_REG(IR_CC_DST)) ||
			!is_single_use(block, i, jump)) {
			return false;
		}
		uint64_t limit = byte ? 0xff : 0xffff;
		*widen = i;
		return value_fits_limit(block, at, op_src(cmp), limit) &&
			   value_fits_limit(block, at, op_src2(cmp), limit);
	}
	return false;
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_SUB) || op_width(op) != 32 ||
		!arg_is(op_dest(op), ARG_REG(IR_CC_DST))) {
		return 0;
	}
	const IrArg *left = op_src(op), *right = op_src2(op);
	if (!is_plain_operand(left) || !is_plain_operand(right) ||
		arg_is(left, ARG_REG(IR_CC_DST)) || arg_is(right, ARG_REG(IR_CC_DST))) {
		return 0;
	}
	int jump = find_any_branch_in_next_insn(block, j), widen = 0;
	uint64_t zero = 0;
	if (jump < 0) {
		return 0;
	}
	const IrOp* br = &block->op[jump];
	if (op_width(br) != 32 || (!arg_is(op_cond(br), ARG_COND(IR_EQ)) &&
							   !arg_is(op_cond(br), ARG_COND(IR_NE)))) {
		return 0;
	}
	if (!is_const(op_src2(br), &zero) || zero) {
		return 0;
	}
	if (!unwritten_through_plain(block, j, jump, left) ||
		!unwritten_through_plain(block, j, jump, right) ||
		!unwritten_through_plain(block, j, jump, &ir_regs[IR_CC_DST])) {
		return 0;
	}
	if (!compare_is_narrowed(block, j, jump, &widen)) {
		return 0;
	}
	if (!op_replace(ir, block, jump,
					OP(IR_OP_BRCOND, ARG_NUM(32), *op_cond(br), *left, *right,
					   *op_target(br)))) {
		return -1;
	}
	if (widen >= 0) {
		op_remove(block, widen);
	}
	return 1;
}

PASS_CHANGE_OPS(fog_cmp_jump, "fog-cmp-jump", "FOG-01", rewrite, RESUME_NEXT);
