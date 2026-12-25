#include "../pass.h"

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	for (int j = 0; j < block->nop; j++) {
		const IrOp* op = &block->op[j];
		if (!op_is(op, IR_OP_MUL) || op_width(op) != 64) {
			continue;
		}
		bool low = false, high = false;
		for (int k = j + 1;
			 k < block->nop && !op_is(&block->op[k], IR_OP_LABEL); k++) {
			low |= op_is(&block->op[k], IR_OP_LO32) &&
				   op_reads(&block->op[k], op_dest(op));
			high |= op_is(&block->op[k], IR_OP_HI32) &&
					op_reads(&block->op[k], op_dest(op));
			if (op_dest(&block->op[k]) &&
				same_arg(op_dest(&block->op[k]), op_dest(op))) {
				break;
			}
		}
		if (low && high) {
			count++;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(singh_wide_multiply, "singh-wide-multiply", "SINGH-24",
				  match);
