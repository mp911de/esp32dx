#include "../pass.h"

enum { RESULT_BYTE, RESULT_WORD, RESULT_DWORD };

static int rewrite(Ir* ir, IrBlock* block) {
	int count = 0;
	static const IrOpcode narrow[] = {[RESULT_BYTE] = IR_OP_SEXT8,
									  [RESULT_WORD] = IR_OP_SEXT16,
									  [RESULT_DWORD] = IR_OP_MOV};
	for (int j = 0; j < block->nop; j++) {
		uint64_t mask = 0, zero = 0;
		const IrOp* op = &block->op[j];
		if (!op_is(op, IR_OP_AND) || op_width(op) != 32 ||
			!is_temp(op_dest(op)) || !is_const(op_src2(op), &mask) ||
			mask != 0x80) {
			continue;
		}
		int flags = 0, size = find_flags_result_log2_size(block, j, &flags),
			jump = next_reader(block, j, op_dest(op));
		if (size < RESULT_BYTE || size > RESULT_DWORD || jump < 0 ||
			!is_only_use_on_straight_path(block, j, jump)) {
			continue;
		}
		const IrOp* br = &block->op[jump];
		bool set =
			op_is(br, IR_OP_BRCOND) && arg_is(op_cond(br), ARG_COND(IR_NE));
		if (!op_is(br, IR_OP_BRCOND) ||
			(!set && !arg_is(op_cond(br), ARG_COND(IR_EQ))) ||
			!same_arg(op_src(br), op_dest(op))) {
			continue;
		}
		if (!is_const(op_src2(br), &zero) || zero) {
			continue;
		}
		if (!op_replace(
				ir, block, jump,
				OP(IR_OP_BRCOND, ARG_NUM(32), ARG_COND(set ? IR_LT : IR_GE),
				   *op_src(br), ARG_CONST(0x0), *op_target(br)))) {
			return CHANGE_FAILED;
		}
		if (!op_replace(ir, block, j,
						OP(narrow[size], ARG_NUM(32), *op_dest(&block->op[j]),
						   *op_cc_dst(&block->op[flags])))) {
			return CHANGE_FAILED;
		}
		count++;
	}
	return count;
}

PASS_CHANGE_BLOCKS(bochs_sign_from_result, "bochs-sign-from-result", "BOCHS-04",
				   rewrite);
