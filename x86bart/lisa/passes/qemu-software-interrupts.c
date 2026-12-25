#include "../pass.h"

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	(void)error;
	(void)size;
	for (int i = 0; i < ir->nblock; i++) {
		for (int j = 0; j < ir->block[i].nop; j++) {
			*matches += op_is(&ir->block[i].op[j], IR_OP_NATIVE_INT);
		}
	}
	return true;
}

const PassInfo pass_qemu_software_interrupts = {"qemu-software-interrupts",
												"QEMU-90", PASS_REPORT, run};
