#include "../pass.h"

static bool plain_body(const IrBlock* block, int from, int to) {
	for (int i = from + 1; i < to; i++) {
		if (!op_pure(&block->op[i])) {
			return false;
		}
	}
	return true;
}

static bool body_feeds_next(const IrBlock* block, int from, int to, int end) {
	for (int i = from + 1; i < to; i++) {
		if (is_reg(op_dest(&block->op[i])) &&
			count_reads(block, op_dest(&block->op[i]), to, end)) {
			return true;
		}
	}
	return false;
}

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = next_insn_start(block, -1), next = 0; j < block->nop;
		 j = next) {
		next = next_insn_start(block, j);
		if (next < block->nop && plain_body(block, j, next) &&
			body_feeds_next(block, j, next, next_insn_start(block, next))) {
			count++;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(bochs_guest_fusion, "bochs-guest-fusion", "BOCHS-13", match);
