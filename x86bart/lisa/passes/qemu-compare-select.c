#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_MOVCOND) || !equals(op_src2(op), 0)) {
		return CHANGE_NONE;
	}
	const IrArg* tested = op_src(op);
	bool set = arg_is(op_cond(op), ARG_COND(IR_NE));
	if ((!set && !arg_is(op_cond(op), ARG_COND(IR_EQ))) || !is_temp(tested)) {
		return CHANGE_NONE;
	}
	int def = find_writer_through_plain(block, at, tested);
	if (def < 0 || !op_is(&block->op[def], IR_OP_SETCOND) ||
		op_reads(&block->op[def], tested) ||
		!is_only_use_on_straight_path(block, def, at)) {
		return CHANGE_NONE;
	}
	const IrOp* from = &block->op[def];
	if (!unwritten_through_plain(block, def, at, op_src(from)) ||
		!unwritten_through_plain(block, def, at, op_src2(from))) {
		return CHANGE_NONE;
	}
	if (!same_arg(op_width_arg(from), op_width_arg(op)) ||
		same_arg(op_true_value(op), tested) ||
		same_arg(op_false_value(op), tested)) {
		return CHANGE_NONE;
	}
	const IrArg* cond = set ? op_cond(from) : cond_inverse(op_cond(from));
	const IrArg* w = op_width_arg(op);
	if (!op_replace(
			ir, block, at,
			OP(IR_OP_MOVCOND, *w, *cond, *op_dest(op), *op_src(from),
			   *op_src2(from), *op_true_value(op), *op_false_value(op)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, def);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(qemu_compare_select, "qemu-compare-select", "QEMU-36", rewrite,
				RESUME_START);
