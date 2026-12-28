#include <stdio.h>

#include "../pass.h"

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	IrOpcode name[128];
	unsigned count[128], n = 0;
	for (int i = 0; i < ir->nblock; i++) {
		const IrBlock* b = &ir->block[i];
		if (b->kind != IR_CODE) {
			continue;
		}
		for (int j = 0; j < b->nop; j++) {
			unsigned k = 0;
			if (!op_real(&b->op[j])) {
				continue;
			}
			while (k < n && b->op[j].code != name[k]) {
				k++;
			}
			if (k == n) {
				if (n == sizeof name / sizeof *name) {
					(void)snprintf(error, size, "too many op names");
					return false;
				}
				name[n] = b->op[j].code;
				count[n++] = 0;
			}
			if (++count[k] == 2) {
				++*matches;
			}
		}
	}
	return true;
}

const PassInfo pass_celio_repeated_op_names = {"celio-repeated-op-names",
											   "CELIO-06", PASS_REPORT, run};
