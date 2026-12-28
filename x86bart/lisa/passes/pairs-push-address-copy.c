#include "../pass.h"

static bool is_push_sequence(const IrBlock* block, int at) {
	uint64_t constant = 0;
	if (at + 2 >= block->nop) {
		return false;
	}
	const IrOp *sub = &block->op[at], *copy = sub + 1, *next = sub + 2;
	if ((!op_is(sub, IR_OP_SUB) && !op_is(sub, IR_OP_ADD)) ||
		op_width(sub) != 32 || !is_temp(op_dest(sub))) {
		return false;
	}
	if (!arg_is(op_src(sub), ARG_REG(IR_ESP)) ||
		!is_const(op_src2(sub), &constant)) {
		return false;
	}
	if (!op_is(copy, IR_OP_MOV) || op_width(copy) != 32 ||
		!is_temp(op_dest(copy))) {
		return false;
	}
	if (!same_arg(op_src(copy), op_dest(sub)) ||
		same_arg(op_dest(copy), op_dest(sub))) {
		return false;
	}
	if ((!op_is(next, IR_OP_ZEXT16) && !op_is(next, IR_OP_ADD)) ||
		op_width(next) != 32 || !same_arg(op_dest(next), op_dest(sub))) {
		return false;
	}
	if (!same_arg(op_src(next), op_dest(sub)) &&
		!same_arg(op_src(next), op_dest(copy))) {
		return false;
	}
	return op_is(next, IR_OP_ZEXT16) || !same_arg(op_src2(next), op_dest(sub));
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	if (!is_push_sequence(block, j)) {
		return CHANGE_NONE;
	}
	const IrOp *sub = &block->op[j], *next = sub + 2;
	const IrArg addr = *op_dest(sub), pointer = *op_dest(&block->op[j + 1]);
	bool add = op_is(next, IR_OP_ADD);
	if (!op_replace(ir, block, j,
					OP(sub->code, ARG_NUM(32), pointer, ARG_REG(IR_ESP),
					   *op_src2(sub)))) {
		return CHANGE_FAILED;
	}
	bool done = add ? op_replace(ir, block, j + 1,
								 OP(IR_OP_ADD, ARG_NUM(32), addr, pointer,
									*op_src2(next)))
					: op_replace(ir, block, j + 1,
								 OP(IR_OP_ZEXT16, ARG_NUM(32), addr, pointer));
	if (!done) {
		return CHANGE_FAILED;
	}
	op_remove(block, j + 2);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(pairs_push_address_copy, "pairs-push-address-copy", "PAIRS-02",
				rewrite, RESUME_NEXT);
