#include "../pass.h"

static int count_writes(const IrBlock* block, const IrArg* value) {
	int n = 0;
	for (int k = 0; k < block->nop; k++) {
		n += op_dest_is(&block->op[k], value);
	}
	return n;
}

static int rewrite(Ir* ir, IrBlock* block, int i) {
	int j = find_only_reader(block, i);
	if (j < 0 || !has_fusible_opcodes(&block->op[i], &block->op[j])) {
		return CHANGE_NONE;
	}
	const IrArg *dest = op_dest(&block->op[j]),
				*first_dest = op_dest(&block->op[i]);
	if (!dest || !is_temp(dest) || same_arg(dest, first_dest) ||
		!is_temp(first_dest) || dest->wide != first_dest->wide ||
		count_writes(block, dest) != 1) {
		return CHANGE_NONE;
	}
	IrArg from = *dest, to = *first_dest;
	for (int k = j; k < block->nop; k++) {
		if ((op_reads(&block->op[k], &from) ||
			 (op_dest_is(&block->op[k], &from))) &&
			!op_substitute(ir, block, k, &from, &to)) {
			return CHANGE_FAILED;
		}
	}
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(celio_reuse_destination, "celio-reuse-destination", "CELIO-59",
				rewrite, RESUME_SAME);
