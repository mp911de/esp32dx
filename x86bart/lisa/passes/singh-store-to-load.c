#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_LOAD)) {
		return false;
	}
	int k = find_prev_impure(block, j);
	if (k < 0 || !op_is(&block->op[k], IR_OP_STORE)) {
		return false;
	}
	Place first = place(block, k), second = place(block, j);
	uint32_t d = second.off - first.off;
	return places_share_base(&first, &second) && d < (uint32_t)first.bytes &&
		   d + (uint32_t)second.bytes <= (uint32_t)first.bytes;
}

PASS_COUNT_OPS(singh_store_to_load, "singh-store-to-load", "SINGH-15", match);
