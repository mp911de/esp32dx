#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_accesses_memory(&block->op[j])) {
		return false;
	}
	return reg_stepped_later(
		block, j,
		trace_segment_base_offset(block, j, op_addr(&block->op[j])).base);
}

PASS_COUNT_OPS(celio_post_indexed, "celio-post-indexed", "CELIO-48", match);
