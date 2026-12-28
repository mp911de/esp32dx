#include "../pass.h"

static bool get_logic_with_const(const IrOp* op, IrOpcode* code,
								 uint64_t* constant) {
	if (op_is(op, IR_OP_ZEXT8)) {
		*code = IR_OP_AND;
		*constant = 0xff;
		return true;
	}
	*code = op->code;
	return (op_is(op, IR_OP_AND) || op_is(op, IR_OP_OR) ||
			op_is(op, IR_OP_XOR)) &&
		   is_const(op_src2(op), constant);
}

static bool get_inverted_logic(const IrOp* op, IrOpcode* code) {
	if (op_is(op, IR_OP_AND)) {
		*code = IR_OP_ANDC;
		return true;
	}
	if (op_is(op, IR_OP_OR)) {
		*code = IR_OP_ORC;
		return true;
	}
	*code = IR_OP_EQV;
	return op_is(op, IR_OP_XOR);
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint64_t c1 = 0, c2 = 0;
	IrOpcode first = IR_OP_AND, second = IR_OP_AND, inverted = IR_OP_AND;
	const IrOp* one = &block->op[j];
	bool first_has_const = get_logic_with_const(one, &first, &c1);
	if (!first_has_const && !op_is(one, IR_OP_NOT) && !op_is(one, IR_OP_XOR)) {
		return CHANGE_NONE;
	}
	int k = find_fusion_partner(block, j), w = op_width(one);
	if (k < 0 || op_width(&block->op[k]) != w) {
		return CHANGE_NONE;
	}
	const IrOp* two = &block->op[k];
	const IrArg *dest = op_dest(two), *first_dest = op_dest(one);
	bool ok = false;
	if (first_has_const && get_logic_with_const(two, &second, &c2) &&
		first == second && same_arg(op_src(two), first_dest)) {
		uint64_t constant = first == IR_OP_AND  ? c1 & c2
							: first == IR_OP_OR ? c1 | c2
												: c1 ^ c2;
		ok = op_replace(ir, block, k,
						OP(first, ARG_NUM(w), *dest, *op_src(one),
						   w == 64 ? ARG_WIDE(constant) : ARG_CONST(constant)));
	} else if (op_is(one, IR_OP_NOT) && op_is(two, IR_OP_NOT)) {
		ok = op_replace(ir, block, k,
						OP(IR_OP_MOV, ARG_NUM(w), *dest, *op_src(one)));
	} else if (op_is(one, IR_OP_XOR) && op_is(two, IR_OP_NOT)) {
		ok = op_replace(
			ir, block, k,
			OP(IR_OP_EQV, ARG_NUM(w), *dest, *op_src(one), *op_src2(one)));
	} else if (op_is(one, IR_OP_NOT) && get_inverted_logic(two, &inverted)) {
		const IrArg* other =
			same_arg(op_src(two), first_dest) ? op_src2(two) : op_src(two);
		if (same_arg(other, first_dest)) {
			return CHANGE_NONE;
		}
		ok = op_replace(ir, block, k,
						OP(inverted, ARG_NUM(w), *dest, *other, *op_src(one)));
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
