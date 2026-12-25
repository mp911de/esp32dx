#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	if (!op_is(&block->op[j], IR_OP_BRCOND)) {
		return false;
	}
	int stores = 0;
	for (int k = j + 1; k < block->nop; k++) {
		const IrOp* op = &block->op[k];
		if (op_is(op, IR_OP_LABEL)) {
			return stores == 1 &&
				   same_arg(op_label(op), op_target(&block->op[j]));
		}
		if (op_is(op, IR_OP_STORE)) {
			stores++;
		} else if (op_real(op) && !op_pure(op)) {
			return false;
		}
	}
	return false;
}

PASS_COUNT_OPS(celio_conditional_store, "celio-conditional-store", "CELIO-69",
			   match);
