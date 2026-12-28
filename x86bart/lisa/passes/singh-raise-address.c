#include <stdlib.h>
#include <string.h>

#include "../pass.h"
#include "../place.h"

static bool mark_address_slice(const IrBlock* block, int i, int j,
							   bool* slice) {
	const IrArg* need[32];
	int n = 0;
	need[n++] = op_addr(&block->op[j]);
	bool any = false;
	for (int k = j - 1; k > i; k--) {
		const IrOp* op = &block->op[k];
		const IrArg* dest = op_dest(op);
		for (int t = 0; dest && t < n; t++) {
			if (!same_arg(need[t], dest)) {
				continue;
			}
			slice[k - i] = true;
			need[t--] = need[--n];
		}
		if (!slice[k - i]) {
			continue;
		}
		any = true;
		if (!is_temp(dest) || n + op->n + 1 > 32) {
			return false;
		}
		for (int v = 0; v < op->n; v++) {
			if (is_temp_or_reg(&op->args[v]) && op_reads(op, &op->args[v])) {
				need[n++] = &op->args[v];
			}
		}
	}
	return any;
}

static bool ops_commute(const IrOp* mover, const IrOp* other) {
	const IrArg *dest = op_dest(mover), *written = op_dest(other);
	return !op_reads(other, dest) &&
		   !(written && (same_arg(written, dest) || op_reads(mover, written)));
}

static bool slice_can_move_up(const IrBlock* block, int i, int j,
							  const bool* slice) {
	for (int k = i + 1; k < j; k++) {
		for (int m = i; slice[k - i] && m < k; m++) {
			if ((m == i || !slice[m - i]) &&
				!ops_commute(&block->op[k], &block->op[m])) {
				return false;
			}
		}
	}
	return true;
}

static int rewrite(Ir* ir, IrBlock* block) {
	(void)ir;
	int count = 0;
	for (int j = 0; j < block->nop; j++) {
		int k = find_separated_pair_head(block, j);
		bool slice[256] = {false};
		if (k < 0 || j - k > 255 || !mark_address_slice(block, k, j, slice) ||
			!slice_can_move_up(block, k, j, slice)) {
			continue;
		}
		int from = k, to = k;
		for (int m = from + 1; m < j; m++) {
			if (slice[m - from]) {
				op_move(block, m, to++);
			}
		}
		count++;
	}
	return count;
}

PASS_CHANGE_BLOCKS(singh_raise_address, "singh-raise-address", "SINGH-55",
				   rewrite);
