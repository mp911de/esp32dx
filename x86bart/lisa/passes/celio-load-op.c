#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	static const IrCode names[] = {IR_OP_ADD, IR_OP_SUB,  IR_OP_MUL, IR_OP_AND,
								   IR_OP_OR,  IR_OP_XOR,  IR_OP_SHL, IR_OP_SHR,
								   IR_OP_SAR, IR_OP_ANDC, IR_OP_ORC, IR_OP_EQV};
	if (!op_is(&block->op[j], IR_OP_LOAD)) {
		return false;
	}
	int use = find_only_reader(block, j);
	for (size_t i = 0; use >= 0 && i < sizeof names / sizeof *names; i++) {
		if (op_is(&block->op[use], names[i])) {
			return true;
		}
	}
	return false;
}

PASS_COUNT_OPS(celio_load_op, "celio-load-op", "CELIO-68", match);
