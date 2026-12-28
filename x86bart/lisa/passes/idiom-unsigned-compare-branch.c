#include "../pass.h"

static int rewrite(Ir* ir, IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	if (!op_is(op, IR_OP_BRCOND) || op_width(op) != 32 ||
		(!arg_is(op_cond(op), ARG_COND(IR_GEU)) &&
		 !arg_is(op_cond(op), ARG_COND(IR_LTU)))) {
		return CHANGE_NONE;
	}
	const IrArg* side[2];
	int found = 0;
	for (int k = 0; k < 2; k++) {
		const IrArg* value = side[k] = op_side(op, k);
		int def =
			is_temp(value) ? find_writer_through_plain(block, at, value) : -1;
		if (def >= 0 &&
			(op_is(&block->op[def], IR_OP_ZEXT8) ||
			 op_is(&block->op[def], IR_OP_ZEXT16)) &&
			op_width(&block->op[def]) == 32) {
			const IrArg* from =
				flag_source(block, def, op_src(&block->op[def]));
			if (same_arg(from, op_src(&block->op[def]))) {
				continue;
			}
			if (!op_replace(
					ir, block, def,
					OP(block->op[def].code, ARG_NUM(32), *value, *from))) {
				return CHANGE_FAILED;
			}
			found = 1;
		} else {
			side[k] = flag_source(block, at, value);
			found |= !same_arg(side[k], value) != 0;
		}
	}
	if (!found) {
		return CHANGE_NONE;
	}
	op = &block->op[at];
	return op_replace(ir, block, at,
					  OP(IR_OP_BRCOND, ARG_NUM(32), *op_cond(op), *side[0],
						 *side[1], *op_target(op)))
			   ? CHANGE_DONE
			   : CHANGE_FAILED;
}

PASS_CHANGE_OPS(idiom_unsigned_compare_branch, "idiom-unsigned-compare-branch",
				"IDIOM-01", rewrite, RESUME_START);
