#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_OR) || op_width(op) != 32) {
		return CHANGE_NONE;
	}
	for (int side = 0; side < 2; side++) {
		const IrArg *high = op_side(op, side), *low = op_other(op, side);
		int hi = find_writer_through_plain(block, at, high),
			lo = find_writer_through_plain(block, at, low);
		uint64_t up = 0, down = 0;
		if (hi < 0 || lo < 0 || !op_is(&block->op[hi], IR_OP_SHL) ||
			!op_is(&block->op[lo], IR_OP_SHR)) {
			continue;
		}
		if (op_width(&block->op[hi]) != 32 || op_width(&block->op[lo]) != 32) {
			continue;
		}
		const IrArg *high_source = op_src(&block->op[hi]),
					*low_source = op_src(&block->op[lo]);
		if (!is_const(op_src2(&block->op[hi]), &up) ||
			!is_const(op_src2(&block->op[lo]), &down) || !up || !down ||
			up > 31 || up + down != 32) {
			continue;
		}
		if (same_arg(high_source, high) || same_arg(low_source, low) ||
			!unwritten_through_plain(block, hi, at, high_source) ||
			!unwritten_through_plain(block, lo, at, low_source)) {
			continue;
		}
		if (!is_only_use_on_straight_path(block, hi, at) ||
			!is_only_use_on_straight_path(block, lo, at)) {
			continue;
		}
		if (!op_replace(
				ir, block, at,
				OP(IR_OP_EXTRACT2, ARG_NUM(32), *op_dest(op), *low_source,
				   *high_source, ARG_NUM((unsigned)down)))) {
			return CHANGE_FAILED;
		}
		op_remove(block, hi > lo ? hi : lo);
		op_remove(block, hi > lo ? lo : hi);
		return CHANGE_DONE;
	}
	return CHANGE_NONE;
}

PASS_CHANGE_OPS(qemu_double_shift, "qemu-double-shift", "QEMU-54", rewrite,
				RESUME_START);
