#include <stdlib.h>
#include <string.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block, int j) {
	int first = 0, second = 0, before = 0;
	int next = find_adjacent_next_access(block, j, &first);
	if (next < 0 || find_adjacent_next_access(block, next, &second) < 0 ||
		first != second) {
		return false;
	}
	for (int k = j - 1; k >= 0; k--) {
		if (!op_accesses_memory(&block->op[k])) {
			continue;
		}
		return find_adjacent_next_access(block, k, &before) != j ||
			   before != first;
	}
	return true;
}

PASS_COUNT_OPS(celio_access_run, "celio-access-run", "CELIO-73", match);
