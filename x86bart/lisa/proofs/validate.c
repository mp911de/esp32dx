#include "input.h"

static bool loaded(const EvalState* state, const EvalAccess* load) {
	bool found = false;
	for (int k = 0; k < state->nload; k++) {
		found |= state->load[k].address == load->address &&
				 state->load[k].size == load->size;
	}
	return found;
}

static uint32_t observed_cc_dst(const EvalState* state) {
	uint32_t cc_op = state->reg[IR_CC_OP];
	if (cc_op < CC_OP_MULB || cc_op > CC_OP_BMILGQ) {
		return state->reg[IR_CC_DST];
	}
	unsigned size = (cc_op - CC_OP_MULB) % 4;
	return size >= 2 ? state->reg[IR_CC_DST]
					 : state->reg[IR_CC_DST] & ((1u << (8u << size)) - 1);
}

int main(void) {
	for (int index = 0; index < INPUT_BLOCKS; index++) {
		EvalMemory memory = {.nseen = 0};
		EvalState start = {.memory = &memory};
		for (int reg = 0; reg < EVAL_REGS; reg++) {
			start.reg[reg] = nondet_u32();
		}
		EvalState old = start, new = start;
		run_block(index, &old, &new);
		for (int reg = 0; reg < EVAL_REGS; reg++) {
			assert(reg == IR_CC_DST || old.reg[reg] == new.reg[reg]);
		}
		assert(observed_cc_dst(&old) == observed_cc_dst(&new));
		assert(!old.exited == !new.exited &&
			   (!old.exited || eval_same(&old.exit, &new.exit)));
		assert(old.nstore == new.nstore);
		for (int k = 0; k < old.nstore; k++) {
			assert(old.store[k].address == new.store[k].address &&
				   old.store[k].size == new.store[k].size &&
				   old.store[k].value == new.store[k].value);
		}
		for (int k = 0; k < old.nload; k++) {
			assert(!old.load[k].faults || loaded(&new, &old.load[k]));
		}
	}
	return 0;
}
