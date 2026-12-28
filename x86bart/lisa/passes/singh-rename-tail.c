#include <stdlib.h>
#include <string.h>

#include "../pass.h"
#include "../place.h"

static int lowest_unused_temp(const IrBlock* block) {
	bool used[IR_MAX_TEMPS] = {false};
	for (int i = 0; i < block->nop; i++) {
		for (int k = 0; k < block->op[i].n; k++) {
			if (is_temp(&block->op[i].args[k])) {
				used[block->op[i].args[k].value] = true;
			}
		}
	}
	for (int i = 0; i < IR_MAX_TEMPS; i++) {
		if (!used[i]) {
			return i;
		}
	}
	return -1;
}

static int rewrite(Ir* ir, IrBlock* block) {
	int count = 0;
	for (int j = 0; j < block->nop; j++) {
		if (!op_is(&block->op[j], IR_OP_LOAD)) {
			continue;
		}
		int k = find_separated_pair_head(block, j),
			fresh = lowest_unused_temp(block);
		const IrArg* dest = op_dest(&block->op[j]);
		bool touched = false;
		if (k < 0 || fresh < 0) {
			continue;
		}
		while (++k < j) {
			touched |= op_reads(&block->op[k], dest) ||
					   (op_dest(&block->op[k]) &&
						same_arg(op_dest(&block->op[k]), dest));
		}
		if (!touched) {
			continue;
		}
		int w = op_width(&block->op[j]);
		bool wide = w == 64;
		if (!op_insert(
				ir, block, j + 1,
				OP(IR_OP_MOV, ARG_NUM(w), *dest, ARG_TEMP(fresh, wide))) ||
			!op_replace(
				ir, block, j,
				OP(IR_OP_LOAD, ARG_NUM(w), ARG_TEMP(fresh, wide),
				   *op_addr(&block->op[j]), *op_size_arg(&block->op[j])))) {
			return CHANGE_FAILED;
		}
		j++;
		count++;
	}
	return count;
}

PASS_CHANGE_BLOCKS(singh_rename_tail, "singh-rename-tail", "SINGH-54", rewrite);
