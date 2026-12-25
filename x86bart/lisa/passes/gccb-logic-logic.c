#include "../pass.h"

static IrCode logic_code_and_const(const IrOp* op, uint64_t* constant) {
	if (op_is(op, IR_OP_ZEXT8)) {
		*constant = 0xff;
		return IR_OP_AND;
	}
	bool known =
		op_is(op, IR_OP_AND) || op_is(op, IR_OP_OR) || op_is(op, IR_OP_XOR);
	return known && is_const(op_src2(op), constant) ? op->code : IR_OPS;
}

static IrCode inverted_logic_code(const IrOp* op) {
	if (op_is(op, IR_OP_AND)) {
		return IR_OP_ANDC;
	}
	if (op_is(op, IR_OP_OR)) {
		return IR_OP_ORC;
	}
	return op_is(op, IR_OP_XOR) ? IR_OP_EQV : IR_OPS;
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t c1 = 0, c2 = 0;
	IrCode first = logic_code_and_const(&block->op[j], &c1);
	bool negate = op_is(&block->op[j], IR_OP_NOT),
		 differ = op_is(&block->op[j], IR_OP_XOR);
	if (first == IR_OPS && !negate && !differ) {
		return 0;
	}
	int k = find_fusion_partner(block, j), w = op_width(&block->op[j]);
	if (k < 0 || op_width(&block->op[k]) != w) {
		return 0;
	}
	const IrOp *one = &block->op[j], *two = &block->op[k];
	const IrArg *dest = op_dest(two), *first_dest = op_dest(one);
	IrCode second = logic_code_and_const(two, &c2);
	bool ok = false;
	if (first != IR_OPS && first == second &&
		same_arg(op_src(two), first_dest)) {
		uint64_t constant = first == IR_OP_AND  ? c1 & c2
							: first == IR_OP_OR ? c1 | c2
												: c1 ^ c2;
		ok = op_replace(ir, block, k,
						OP(first, ARG_NUM(w), *dest, *op_src(one),
						   w == 64 ? ARG_WIDE(constant) : ARG_CONST(constant)));
	} else if (negate && op_is(two, IR_OP_NOT)) {
		ok = op_replace(ir, block, k,
						OP(IR_OP_MOV, ARG_NUM(w), *dest, *op_src(one)));
	} else if (differ && op_is(two, IR_OP_NOT)) {
		ok = op_replace(
			ir, block, k,
			OP(IR_OP_EQV, ARG_NUM(w), *dest, *op_src(one), *op_src2(one)));
	} else if (negate && inverted_logic_code(two) != IR_OPS) {
		const IrArg* other =
			same_arg(op_src(two), first_dest) ? op_src2(two) : op_src(two);
		if (same_arg(other, first_dest)) {
			return 0;
		}
		ok = op_replace(ir, block, k,
						OP(inverted_logic_code(two), ARG_NUM(w), *dest, *other,
						   *op_src(one)));
	} else {
		return 0;
	}
	if (!ok) {
		return -1;
	}
	op_remove(block, j);
	return 1;
}

PASS_CHANGE_OPS(gccb_logic_logic, "gccb-logic-logic", "GCCB-16", rewrite,
				RESUME_START);
