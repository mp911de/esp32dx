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

uint8_t __CPROVER_uninterpreted_start_byte(uint32_t address);

#define EVAL_REGS IR_REGS
#define EVAL_RAM (0xa0000u - 3)

typedef struct {
	uint32_t reg[EVAL_REGS], env[IR_FIELDS], insn, steps;
	int nstore;
} EvalSnapshot;

typedef struct {
	uint32_t address, size, value;
	bool may_fault;
	EvalSnapshot leave;
} EvalAccess;

typedef enum {
	EVAL_RUNNING,
	EVAL_EXITED,
	EVAL_EXITED_WITHOUT_KEY
} EvalProgress;

typedef struct {
	uint32_t reg[EVAL_REGS], env[IR_FIELDS], code, steps, insn, insn_cc_op;
	uint64_t temp[EVAL_TEMPS];
	bool set[EVAL_TEMPS];
	EvalProgress progress;
	IrArg exit;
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

static EvalSnapshot eval_snapshot(const EvalState* state) {
	EvalSnapshot leave = {
		.insn = state->insn, .steps = state->steps, .nstore = state->nstore};
	for (int reg = 0; reg < EVAL_REGS; reg++) {
		leave.reg[reg] = state->reg[reg];
	}
	for (int field = 0; field < IR_FIELDS; field++) {
		leave.env[field] = state->env[field];
	}
	leave.reg[IR_EIP] = state->insn;
	if (state->insn_cc_op) {
		leave.reg[IR_CC_OP] = state->insn_cc_op;
	}
	return leave;
}

static uint32_t eval_load(EvalState* state, uint32_t address, uint32_t size) {
	uint32_t value = 0;
	bool may_fault = address >= EVAL_RAM;
	for (uint32_t at = 0; at < size / 8; at++) {
		bool stored = false;
		uint8_t byte = __CPROVER_uninterpreted_start_byte(address + at);
		for (int k = EVAL_ACCESSES - 1; k >= 0; k--) {
			const EvalAccess* store = &state->store[k];
			for (uint32_t from = 0; from < 4; from++) {
				if (!stored && k < state->nstore && from < store->size / 8 &&
					store->address + from == address + at) {
					byte = (uint8_t)(store->value >> (8 * from));
					stored = true;
				}
			}
		}
		may_fault |= !stored;
		value |= (uint32_t)byte << (8 * at);
	}
	assert(state->nload < EVAL_ACCESSES);
	state->load[state->nload++] = (EvalAccess){.address = address,
											   .size = size,
											   .may_fault = may_fault,
											   .leave = eval_snapshot(state)};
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

static uint64_t eval_peek_as(EvalState* state, int width, uint64_t address,
							 unsigned memop) {
	uint64_t value = eval_load_as(state, width, address, memop);
	state->nload--;
	return value;
}

static void eval_store(EvalState* state, uint64_t address, uint32_t size,
					   uint64_t value) {
	assert(state->nstore < EVAL_ACCESSES);
	EvalSnapshot leave = eval_snapshot(state);
	state->store[state->nstore++] =
		(EvalAccess){.address = (uint32_t)address,
					 .size = size,
					 .value = (uint32_t)value & eval_size_mask(size),
					 .may_fault = true,
					 .leave = leave};
}

static void eval_exit(EvalState* state, uint32_t kind, uint32_t key) {
	state->progress =
		kind == IR_ARG_NONE ? EVAL_EXITED_WITHOUT_KEY : EVAL_EXITED;
	state->exit = (IrArg){.value = key, .kind = kind};
}

static void eval_leave(EvalState* state, uint32_t kind, uint32_t segment) {
	uint32_t ip = state->reg[IR_EIP];
	bool near = state->env[IR_SEL1] == state->code && ip <= 0xffff;
	eval_exit(state, near ? kind : IR_ARG_NONE, near ? segment << 16 | ip : ip);
}

static void eval_insn(EvalState* state, uint32_t address, uint32_t cc_op) {
	state->insn = address;
	state->insn_cc_op = cc_op;
}

static void eval_charge(EvalState* state, uint64_t count) {
	state->steps += (uint32_t)count;
}

#endif
