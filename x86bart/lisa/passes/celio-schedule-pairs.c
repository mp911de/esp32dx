#include <string.h>

#include "../pass.h"

static bool is_single_use_fusible_pair(const IrBlock* block, int i, int j) {
	const IrArg* dest = op_dest(&block->op[i]);
	return dest && is_temp(dest) && op_reads(&block->op[j], dest) &&
		   has_fusible_opcodes(&block->op[i], &block->op[j]) &&
		   is_only_use_on_straight_path(block, i, j);
}

static bool can_move_down(const IrBlock* block, int i, int j) {
	const IrOp* op = &block->op[i];
	if (!op_pure(op)) {
		return false;
	}
	for (int n = 0; op_input(op, n); n++) {
		if (!unwritten_between(block, i, j, op_input(op, n))) {
			return false;
		}
	}
	return true;
}

static int rewrite(Ir* ir, IrBlock* block) {
	(void)ir;
	int count = 0;
	for (int j = block->nop - 1; j > 0; j--) {
		if (!op_real(&block->op[j]) || op_is(&block->op[j], IR_OP_BR) ||
			op_is(&block->op[j], IR_OP_JUMP)) {
			continue;
		}
		int near = j - 1;
		while (near >= 0 && !op_real(&block->op[near])) {
			near--;
		}
		if (near < 0 || is_single_use_fusible_pair(block, near, j)) {
			continue;
		}
		for (int k = near - 1; k >= 0 && straight_between(block, k, j); k--) {
			if (!is_single_use_fusible_pair(block, k, j) ||
				!can_move_down(block, k, j)) {
				continue;
			}
			op_move(block, k, j - 1);
			count++;
			break;
		}
	}
	return count;
}

PASS_CHANGE_BLOCKS(celio_schedule_pairs, "celio-schedule-pairs", "CELIO-58",
				   rewrite);
