#include <stdlib.h>

#include "../pass.h"
#include "../place.h"

static unsigned match(const IrBlock* block) {
	unsigned found = 0;
	struct {
		Place at;
		int count;
		bool valid;
	} entry[6] = {0};
	int count = 0;
	for (int j = 0; j < block->nop; j++) {
		if (op_is(&block->op[j], IR_OP_LABEL)) {
			for (int e = 0; e < 6; e++) {
				entry[e].valid = false;
			}
		}
		count += op_real(&block->op[j]);
		if (!op_is(&block->op[j], IR_OP_LOAD)) {
			continue;
		}
		Place p = place(block, j);
		int hit = -1, to = 0;
		for (int e = 0; e < 6; e++) {
			bool nearby = entry[e].valid && count - entry[e].count <= 64 &&
						  places_share_base(&entry[e].at, &p);
			if (nearby && entry[e].at.off / 64 == p.off / 64) {
				hit = e;
			}
			if (entry[to].valid &&
				(!entry[e].valid || entry[e].count < entry[to].count)) {
				to = e;
			}
		}
		if (hit >= 0) {
			entry[hit].valid = false;
			found++;
			continue;
		}
		entry[to].at = p;
		entry[to].count = count;
		entry[to].valid = true;
	}
	return found;
}

PASS_COUNT_BLOCKS(singh_load_history, "singh-load-history", "SINGH-41", match);
