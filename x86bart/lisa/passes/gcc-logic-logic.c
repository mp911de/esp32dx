#include "../pass.h"

enum { NOT_LOGIC = IR_OPS };

typedef enum { FIRST_OTHER, FIRST_CONST, FIRST_NOT, FIRST_XOR } FirstOp;

static IrOpcode logic_code_and_const(const IrOp* op, uint64_t* constant) {
	if (op_is(op, IR_OP_ZEXT8)) {
		*constant = 0xff;
		return IR_OP_AND;
	}
	bool known =
		op_is(op, IR_OP_AND) || op_is(op, IR_OP_OR) || op_is(op, IR_OP_XOR);
	return known && is_const(op_src2(op), constant) ? op->code : NOT_LOGIC;
}

static IrOpcode inverted_logic_code(const IrOp* op) {
	if (op_is(op, IR_OP_AND)) {
		return IR_OP_ANDC;
	}
	if (op_is(op, IR_OP_OR)) {
		return IR_OP_ORC;
	}
	return op_is(op, IR_OP_XOR) ? IR_OP_EQV : NOT_LOGIC;
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t c1 = 0, c2 = 0;
	IrOpcode first = logic_code_and_const(&block->op[j], &c1);
	FirstOp kind = op_is(&block->op[j], IR_OP_NOT)   ? FIRST_NOT
				   : op_is(&block->op[j], IR_OP_XOR) ? FIRST_XOR
				   : first != NOT_LOGIC              ? FIRST_CONST
													 : FIRST_OTHER;
	if (kind == FIRST_OTHER) {
		return CHANGE_NONE;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0 || op_width(&block->op[k]) != w) {
		return CHANGE_NONE;
	}
	const IrOp *one = &block->op[j], *two = &block->op[k];
	const IrArg *dest = op_dest(two), *first_dest = op_dest(one);
	IrOpcode second = logic_code_and_const(two, &c2);
	bool ok = false;
	if (first != NOT_LOGIC && first == second &&
		same_arg(op_src(two), first_dest)) {
		uint64_t constant = first == IR_OP_AND  ? c1 & c2
							: first == IR_OP_OR ? c1 | c2
												: c1 ^ c2;
		ok = op_replace(ir, block, k,
						OP(first, ARG_NUM(w), *dest, *op_src(one),
						   w == 64 ? ARG_WIDE(constant) : ARG_CONST(constant)));
	} else if (kind == FIRST_NOT && op_is(two, IR_OP_NOT)) {
		ok = op_replace(ir, block, k,
						OP(IR_OP_MOV, ARG_NUM(w), *dest, *op_src(one)));
	} else if (kind == FIRST_XOR && op_is(two, IR_OP_NOT)) {
		ok = op_replace(
			ir, block, k,
			OP(IR_OP_EQV, ARG_NUM(w), *dest, *op_src(one), *op_src2(one)));
	} else if (kind == FIRST_NOT && inverted_logic_code(two) != NOT_LOGIC) {
		const IrArg* other =
			same_arg(op_src(two), first_dest) ? op_src2(two) : op_src(two);
		if (same_arg(other, first_dest)) {
			return CHANGE_NONE;
		}
		ok = op_replace(ir, block, k,
						OP(inverted_logic_code(two), ARG_NUM(w), *dest, *other,
						   *op_src(one)));
	} else {
		return CHANGE_NONE;
	}
	if (!ok) {
		return CHANGE_FAILED;
	}
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_logic_logic, "gcc-logic-logic", "GCC-30", rewrite,
				RESUME_START);
