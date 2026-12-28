#include "../pass.h"

static bool is_data_segment_base(const IrArg* value) {
	return is_reg(value) && value->value >= IR_ES_BASE &&
		   value->value <= IR_GS_BASE && value->value != IR_CS_BASE;
}

static unsigned match(const IrBlock* block, int j) {
	uint64_t constant = 0;
	const IrOp* op = &block->op[j];
	int k = next_real(block, j);
	if (k < 0 || !(op_is(op, IR_OP_ADD) && is_data_segment_base(op_src(op)) &&
				   is_const(op_src2(op), &constant))) {
		return false;
	}
	return op_is(&block->op[k], IR_OP_LOAD) &&
		   is_only_use_on_straight_path(block, j, k);
}

PASS_COUNT_OPS(singh_load_global, "singh-load-global", "SINGH-20", match);
