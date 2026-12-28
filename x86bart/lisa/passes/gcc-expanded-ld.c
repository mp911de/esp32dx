#include "../pass.h"

static int find_shift_operand(const IrBlock* block, int add) {
	for (int side = 0; side < 2; side++) {
		const IrArg* index = op_side(&block->op[add], side);
		if (!is_temp(index) ||
			!is_temp_or_reg(op_other(&block->op[add], side))) {
			continue;
		}
		int at = find_last_writer(block, add, index);
		uint64_t n = 0;
		if (at < 0 || !op_is(&block->op[at], IR_OP_SHL) ||
			op_width(&block->op[at]) != 32 ||
			!is_const(op_src2(&block->op[at]), &n)) {
			continue;
		}
		if (n >= 1 && n <= 3 && is_only_use_on_straight_path(block, at, add)) {
			return at;
		}
	}
	return NONE;
}

typedef enum { ADD_IMMEDIATE, SHIFT_AND_ADD } AddressForm;

static int rewrite(Ir* ir, IrBlock* block, int j) {
	(void)ir;
	if (!is_load32(&block->op[j], true)) {
		return CHANGE_NONE;
	}
	int add = find_last_writer(block, j, op_addr(&block->op[j])), shl = NONE;
	if (add < 0 || !op_is(&block->op[add], IR_OP_ADD) ||
		op_width(&block->op[add]) != 32) {
		return CHANGE_NONE;
	}
	if (!is_only_use_on_straight_path(block, add, j) ||
		!can_cross(block, add, add + 1, j)) {
		return CHANGE_NONE;
	}
	AddressForm form =
		fits_imm12(op_src2(&block->op[add])) ? ADD_IMMEDIATE : SHIFT_AND_ADD;
	if (form == SHIFT_AND_ADD) {
		shl = find_shift_operand(block, add);
		if (shl == NONE || !can_cross(block, shl, shl + 1, add) ||
			!can_cross(block, shl, add + 1, j)) {
			return CHANGE_NONE;
		}
	}
	if (add == j - 1 && (form == ADD_IMMEDIATE || shl == j - 2)) {
		return CHANGE_NONE;
	}
	if (add != j - 1) {
		op_move(block, add, j - 1);
	}
	if (form == SHIFT_AND_ADD && shl != j - 2) {
		op_move(block, shl, j - 2);
	}
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(gcc_expanded_ld, "gcc-expanded-ld", "GCC-06", rewrite,
				RESUME_NEXT);
