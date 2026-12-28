#include <stdlib.h>
#include <string.h>

#include "../pass.h"

typedef struct {
	bool slot[SLOTS];
} Live;

static bool shows_registers(const IrOp* op) {
	return op_may_fault(op) || op_hidden_writes(op) ||
		   op_is(op, IR_OP_READ_EFLAGS);
}

static void live_before_op(const IrBlock* block, int at, Live* live,
						   const Live* before) {
	const IrOp* op = &block->op[at];
	const IrArg* dest = op_dest(op);
	if (op_ends_flow(op)) {
		*live = (Live){{false}};
	}
	if (op_is_branch(op)) {
		int label = find_label(block, op_target(op));
		for (int slot = 0; slot < SLOTS; slot++) {
			live->slot[slot] |= before[label].slot[slot];
		}
	}
	if (dest) {
		live->slot[slot_of(dest)] = false;
	}
	for (int slot = 0; shows_registers(op) && slot < IR_REGS; slot++) {
		live->slot[slot] = true;
	}
	for (int k = 0; k < op->n; k++) {
		if (ir_forms[op->code].reads >> k & 1 && is_temp_or_reg(&op->args[k])) {
			live->slot[slot_of(&op->args[k])] = true;
		}
	}
}

static int rewrite(Ir* ir, IrBlock* block) {
	(void)ir;
	if (!only_branches_forward(block)) {
		return 0;
	}
	Live live = {{false}},
		 *before = alloc_zeroed((size_t)block->nop, sizeof live);
	bool* removed = alloc_zeroed((size_t)block->nop, sizeof *removed);
	memset(live.slot, true, IR_REGS);
	int matches = 0;
	for (int at = block->nop - 1; at >= 0; at--) {
		const IrArg* dest = op_dest(&block->op[at]);
		if (dest && op_only_computes_dest(&block->op[at]) &&
			!live.slot[slot_of(dest)]) {
			removed[at] = true;
			matches++;
			continue;
		}
		live_before_op(block, at, &live, before);
		before[at] = live;
	}
	free(before);
	int kept = 0;
	for (int at = 0; at < block->nop; at++) {
		if (!removed[at]) {
			block->op[kept++] = block->op[at];
		}
	}
	free(removed);
	block->nop = kept;
	return matches;
}

PASS_CHANGE_BLOCKS(idiom_dead_writes, "idiom-dead-writes", "IDIOM-11", rewrite);
