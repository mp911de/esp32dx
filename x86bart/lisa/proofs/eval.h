#ifndef BART_EVAL_H
#define BART_EVAL_H

#include "ir.h"
#include "sem.h"

static void eval_assume_qemu_flags(uint32_t dst, uint32_t src1, uint32_t src2,
								   uint32_t cc_op) {
	__CPROVER_assume(cc_op < CC_OP_NB &&
					 (cc_op < CC_OP_MULB || cc_op > CC_OP_BMILGQ ||
					  (cc_op - CC_OP_MULB) % 4 != 3));
	if (cc_op >= CC_OP_INCB && cc_op <= CC_OP_DECQ) {
		__CPROVER_assume(src1 <= 1);
	}
	if (cc_op == CC_OP_ADCX || cc_op == CC_OP_ADCOX) {
		__CPROVER_assume(dst <= 1);
	}
	if (cc_op == CC_OP_ADOX || cc_op == CC_OP_ADCOX) {
		__CPROVER_assume(src2 <= 1);
	}
}

static uint32_t eval_flags_all(uint32_t dst, uint32_t src1, uint32_t src2,
							   uint32_t cc_op) {
	eval_assume_qemu_flags(dst, src1, src2, cc_op);
	return sem_flags_all(dst, src1, src2, cc_op);
}

static uint32_t eval_flags_c(uint32_t dst, uint32_t src1, uint32_t src2,
							 uint32_t cc_op) {
	eval_assume_qemu_flags(dst, src1, src2, cc_op);
	return sem_flags_c(dst, src1, src2, cc_op);
}

#define EVAL_REGS IR_REGS

typedef struct {
	uint32_t address, size, value;
	bool faults;
} EvalAccess;

typedef struct {
	EvalAccess seen[2 * EVAL_ACCESSES];
	int nseen;
} EvalMemory;

typedef struct {
	uint32_t reg[EVAL_REGS];
	uint64_t temp[EVAL_TEMPS];
	bool set[EVAL_TEMPS];
	bool exited;
	IrArg exit;
	EvalMemory* memory;
	EvalAccess store[EVAL_ACCESSES], load[EVAL_ACCESSES];
	int nstore, nload;
} EvalState;

static bool eval_same(const IrArg* first, const IrArg* second) {
	return first->kind == second->kind && first->value == second->value;
}

static uint64_t eval_temp(const EvalState* state, int temp) {
	assert(state->set[temp]);
	return state->temp[temp];
}

static uint32_t eval_size_mask(uint32_t size) {
	return size == 32 ? ~0u : (1u << size) - 1;
}

static uint32_t eval_load(EvalState* state, uint32_t address, uint32_t size) {
	bool found = false;
	uint32_t value = 0;
	for (int k = state->nstore - 1; k >= 0; k--) {
		const EvalAccess* store = &state->store[k];
		if (!found && store->address == address && store->size == size) {
			value = store->value;
			found = true;
		}
	}
	assert(state->nload < EVAL_ACCESSES);
	state->load[state->nload++] =
		(EvalAccess){.address = address, .size = size, .faults = !found};
	EvalMemory* memory = state->memory;
	for (int k = 0; k < memory->nseen; k++) {
		const EvalAccess* seen = &memory->seen[k];
		if (!found && seen->address == address && seen->size == size) {
			value = seen->value;
			found = true;
		}
	}
	if (!found) {
		value = nondet_u32() & eval_size_mask(size);
	}
	assert(memory->nseen < 2 * EVAL_ACCESSES);
	memory->seen[memory->nseen++] =
		(EvalAccess){.address = address, .size = size, .value = value};
	return value;
}

static uint64_t eval_load_as(EvalState* state, int width, uint64_t address,
							 unsigned memop) {
	uint32_t size = 8u << (memop / 2);
	uint64_t value = eval_load(state, (uint32_t)address, size);
	if (!(memop & 1)) {
		return value;
	}
	return size == 8    ? sem_sext8(width, value)
		   : size == 16 ? sem_sext16(width, value)
						: sem_sext32(width, value);
}

static void eval_store(EvalState* state, uint64_t address, uint32_t size,
					   uint64_t value) {
	assert(state->nstore < EVAL_ACCESSES);
	state->store[state->nstore++] =
		(EvalAccess){.address = (uint32_t)address,
					 .size = size,
					 .value = (uint32_t)value & eval_size_mask(size)};
}

#endif
