#include "input.h"

static uint32_t observed_cc_dst(const uint32_t* reg) {
	uint32_t cc_op = reg[IR_CC_OP];
	if (cc_op < CC_OP_MULB || cc_op > CC_OP_BMILGQ) {
		return reg[IR_CC_DST];
	}
	unsigned size = (cc_op - CC_OP_MULB) % 4;
	return size >= 2 ? reg[IR_CC_DST]
					 : reg[IR_CC_DST] & ((1u << (8u << size)) - 1);
}

static bool same_leave(const EvalSnapshot* old, const EvalSnapshot* new) {
	bool same = old->insn == new->insn && old->steps == new->steps &&
				old->nstore == new->nstore &&
				observed_cc_dst(old->reg) == observed_cc_dst(new->reg);
	for (int reg = 0; reg < EVAL_REGS; reg++) {
		same &= reg == IR_CC_DST || old->reg[reg] == new->reg[reg];
	}
	for (int field = 0; field < IR_FIELDS; field++) {
		same &= old->env[field] == new->env[field];
	}
	return same;
}

static bool loaded(const EvalState* state, const EvalAccess* load) {
	bool found = false;
	for (int k = 0; k < EVAL_ACCESSES; k++) {
		found |= k < state->nload && state->load[k].address == load->address &&
				 state->load[k].size == load->size &&
				 same_leave(&state->load[k].leave, &load->leave);
	}
	return found;
}

int main(void) {
	for (int index = 0; index < INPUT_BLOCKS; index++) {
		EvalState start = {.steps = 0};
		for (int reg = 0; reg < EVAL_REGS; reg++) {
			start.reg[reg] = nondet_u32();
		}
		for (int field = 0; field < IR_FIELDS; field++) {
			start.env[field] = nondet_u32();
		}
		start.code = start.env[IR_SEL1];
		EvalState old = start, new = start;
		run_block(index, &old, &new);
		for (int step = 1; step < INPUT_STEPS && old.steps != new.steps;
			 step++) {
			run_next(INPUT_JOINED ? &new : &old);
		}
		for (int reg = 0; reg < EVAL_REGS; reg++) {
			assert(reg == IR_CC_DST || old.reg[reg] == new.reg[reg]);
		}
		for (int field = 0; field < IR_FIELDS; field++) {
			assert(old.env[field] == new.env[field]);
		}
		assert(observed_cc_dst(old.reg) == observed_cc_dst(new.reg));
		assert(
			old.progress == new.progress &&
			(old.progress == EVAL_RUNNING || eval_same(&old.exit, &new.exit)));
		assert(old.steps == new.steps);
		assert(old.nstore == new.nstore);
		for (int k = 0; k < EVAL_ACCESSES; k++) {
			if (k >= old.nstore) {
				continue;
			}
			assert(old.store[k].address == new.store[k].address &&
				   old.store[k].size == new.store[k].size &&
				   old.store[k].value == new.store[k].value);
			assert(same_leave(&old.store[k].leave, &new.store[k].leave));
		}
		for (int k = 0; k < EVAL_ACCESSES; k++) {
			assert(k >= old.nload || !old.load[k].may_fault ||
				   loaded(&new, &old.load[k]));
		}
		for (int k = 0; k < EVAL_ACCESSES; k++) {
			assert(k >= new.nload || !new.load[k].may_fault ||
				   loaded(&old, &new.load[k]));
		}
	}
	return 0;
}
