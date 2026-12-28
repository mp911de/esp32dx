#include <stdlib.h>
#include <string.h>

#include "../pass.h"
#include "../place.h"

static bool stack_accessed(const IrBlock* block, int at) {
	Origin p = trace_segment_base_offset(block, at, op_addr(&block->op[at]));
	return arg_is(p.segment, ARG_REG(IR_SS_BASE)) ||
		   arg_is(p.base, ARG_REG(IR_SS_BASE));
}

static unsigned match(const IrBlock* block, int j) {
	if (!op_accesses_memory(&block->op[j]) || !stack_accessed(block, j)) {
		return false;
	}
	int next = j + 1;
	while (next < block->nop && !op_accesses_memory(&block->op[next])) {
		next++;
	}
	return next < block->nop && straight_between(block, j, next) &&
		   op_is(&block->op[next], block->op[j].code) &&
		   op_bytes(&block->op[next]) == op_bytes(&block->op[j]) &&
		   stack_accessed(block, next);
}

PASS_COUNT_OPS(celio_stack_run, "celio-stack-run", "CELIO-46", match);
