#include "../pass.h"

typedef enum { STACK_IN_SYNC, STACK_SYNC_PENDING } StackState;

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	StackState stack = STACK_IN_SYNC;
	for (int j = next_insn_start(block, -1), end = 0; j < block->nop; j = end) {
		end = next_insn_start(block, j);
		bool read = false, write = false, memory = false;
		for (int k = j + 1; k < end; k++) {
			const IrOp* op = &block->op[k];
			const IrArg* dest = op_dest(op);
			read |= op_reads(op, &ir_regs[IR_ESP]);
			write |= dest && arg_is(dest, ARG_REG(IR_ESP));
			memory |= op_accesses_memory(op);
		}
		if (write && memory) {
			stack = STACK_SYNC_PENDING;
		} else if (stack == STACK_SYNC_PENDING && (read || write)) {
			stack = STACK_IN_SYNC;
			count++;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(fog_stack_sync, "fog-stack-sync", "FOG-22", match);
