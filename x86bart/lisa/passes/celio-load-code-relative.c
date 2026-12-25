#include "../pass.h"

static unsigned match(const IrBlock* block, int j) {
	const IrOp* op = &block->op[j];
	if (!op_is(op, IR_OP_ADD) || (!arg_is(op_src(op), ARG_REG(IR_CS_BASE)) &&
								  !arg_is(op_src2(op), ARG_REG(IR_CS_BASE)))) {
		return false;
	}
	int use = find_only_reader(block, j);
	return use >= 0 && op_is(&block->op[use], IR_OP_LOAD);
}

PASS_COUNT_OPS(celio_load_code_relative, "celio-load-code-relative", "CELIO-31",
			   match);
