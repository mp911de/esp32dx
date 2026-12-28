#include "../pass.h"

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	static struct {
		IrOpcode first, second;
		unsigned count;
	} pair[4096];
	int n = 0;
	unsigned most = 0;
	for (int i = 0; i < ir->nblock; i++) {
		const IrBlock* block = &ir->block[i];
		if (block->kind != IR_CODE) {
			continue;
		}
		IrOpcode last = IR_OPS;
		for (int j = 0; j < block->nop; j++) {
			const IrOp* op = &block->op[j];
			if (op_is(op, IR_OP_LABEL)) {
				last = IR_OPS;
			}
			if (!op_real(op)) {
				continue;
			}
			int k = 0;
			while (last != IR_OPS && k < n &&
				   !(pair[k].first == last && pair[k].second == op->code)) {
				k++;
			}
			if (last != IR_OPS && k < 4096) {
				if (k == n) {
					pair[n].first = last;
					pair[n].second = op->code;
					pair[n++].count = 0;
				}
				if (++pair[k].count > most) {
					most = pair[k].count;
				}
			}
			last = op->code;
		}
	}
	if (most > 1) {
		*matches = most;
	}
	return true;
}

const PassInfo pass_ho_common_pair = {"ho-common-pair", "HO-21", PASS_REPORT,
									  run};
