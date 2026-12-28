#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	int use = find_only_reader(block, j);
	return use >= 0 && next_real(block, j) == use &&
		   has_fusible_opcodes(&block->op[j], &block->op[use]);
}

PASS_COUNT_OPS(celio_fusible_pairs, "celio-fusible-pairs", "CELIO-33", match);
