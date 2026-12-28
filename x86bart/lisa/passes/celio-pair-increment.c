#include <stdlib.h>
#include <string.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block, int j) {
	int step = 0, second = find_adjacent_next_access(block, j, &step);
	return second >= 0 &&
		   reg_stepped_later(
			   block, second,
			   trace_segment_base_offset(block, j, op_addr(&block->op[j]))
				   .base);
}

PASS_COUNT_OPS(celio_pair_increment, "celio-pair-increment", "CELIO-52", match);
