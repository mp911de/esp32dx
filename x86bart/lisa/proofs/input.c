#include <stdio.h>
#include <string.h>

#include "ir.h"
#include "pass.h"
#include "tier.h"

#define TEMPS 64

static const char* const semantics[IR_OPS] = {
	[IR_OP_MOV] = "mov",
	[IR_OP_NOT] = "not",
	[IR_OP_NEG] = "neg",
	[IR_OP_SEXT8] = "sext8",
	[IR_OP_SEXT16] = "sext16",
	[IR_OP_SEXT32] = "sext32",
	[IR_OP_ZEXT8] = "zext8",
	[IR_OP_ZEXT16] = "zext16",
	[IR_OP_ZEXT32] = "zext32",
	[IR_OP_LO32] = "lo32",
	[IR_OP_HI32] = "hi32",
	[IR_OP_BSWAP32] = "bswap32",
	[IR_OP_ADD] = "add",
	[IR_OP_SUB] = "sub",
	[IR_OP_MUL] = "mul",
	[IR_OP_AND] = "and",
	[IR_OP_OR] = "or",
	[IR_OP_XOR] = "xor",
	[IR_OP_ANDC] = "andc",
	[IR_OP_ORC] = "orc",
	[IR_OP_EQV] = "eqv",
	[IR_OP_SHL] = "shl",
	[IR_OP_SHR] = "shr",
	[IR_OP_SAR] = "sar",
	[IR_OP_ROTL] = "rotl",
	[IR_OP_ROTR] = "rotr",
	[IR_OP_CLZ] = "clz",
	[IR_OP_CTZ] = "ctz",
	[IR_OP_SETCOND] = "setcond",
	[IR_OP_MOVCOND] = "movcond",
	[IR_OP_DEPOSIT] = "deposit",
	[IR_OP_EXTRACT] = "extract",
	[IR_OP_SEXTRACT] = "sextract",
	[IR_OP_EXTRACT2] = "extract2",
};

static bool same_op(const IrOp* first, const IrOp* second) {
	if (first->code != second->code || first->n != second->n) {
		return false;
	}
	for (int k = 0; k < first->n; k++) {
		if (first->args[k].kind != second->args[k].kind ||
			first->args[k].value != second->args[k].value ||
			first->args[k].wide != second->args[k].wide) {
			return false;
		}
	}
	return true;
}

static bool spoil(const IrBlock* before, IrBlock* after) {
	int at = 0;
	while (at < before->nop && at < after->nop &&
		   same_op(&before->op[at], &after->op[at])) {
		at++;
	}
	if (at == before->nop && at == after->nop) {
		return false;
	}
	for (int last = after->nop - 1; last >= at; last--) {
		if (op_is(&after->op[last], IR_OP_COUNT)) {
			after->op[last].args[0].value++;
			return true;
		}
	}
	for (; at < after->nop; at++) {
		IrOp* op = &after->op[at];
		for (int k = op->n - 1; k >= 0; k--) {
			if (ir_forms[op->code].reads >> k & 1) {
				bool is_one =
					op->args[k].kind == IR_ARG_CONST && op->args[k].value == 1;
				op->args[k] =
					(IrArg){.value = is_one ? 2 : 1, .kind = IR_ARG_CONST};
				return true;
			}
		}
	}
	return false;
}

static bool label_later(const IrBlock* block, int from, const IrArg* label) {
	for (int at = from + 1; at < block->nop; at++) {
		if (op_is(&block->op[at], IR_OP_LABEL) &&
			same_arg(&block->op[at].args[0], label)) {
			return true;
		}
	}
	return false;
}

static bool value_text(const IrArg* arg, char* text, size_t size) {
	unsigned long long value = arg->value;
	if (arg->kind == IR_ARG_CONST || arg->kind == IR_ARG_WIDE) {
		(void)snprintf(text, size, "0x%llxull", value);
	} else if (arg->kind == IR_ARG_TEMP && value < TEMPS) {
		(void)snprintf(text, size, "eval_temp(state, %llu)", value);
	} else if (arg->kind == IR_ARG_REG && value < IR_REGS) {
		(void)snprintf(text, size, "(uint64_t)state->reg[%llu]", value);
	} else {
		return false;
	}
	return true;
}

static bool print_put(const IrArg* dest, const char* expression) {
	unsigned long long index = dest->value;
	if (dest->kind == IR_ARG_TEMP && index < TEMPS) {
		(void)printf("    state->temp[%llu] = %s;\n", index, expression);
		(void)printf("    state->set[%llu] = true;\n", index);
	} else if (dest->kind == IR_ARG_REG && index < IR_REGS) {
		(void)printf("    state->reg[%llu] = (uint32_t)(%s);\n", index,
					 expression);
	} else {
		return false;
	}
	return true;
}

static bool print_op(const IrOp* op) {
	const IrArg* args = op->args;
	char values[4][64], expression[512];
	int nvalues = 0, width = (int)args[0].value;
	unsigned long long cond = args[1].value;
	for (int k = 0; k < op->n; k++) {
		if (!(ir_forms[op->code].reads >> k & 1)) {
			continue;
		}
		if (nvalues == 4 || !value_text(&args[k], values[nvalues], 64)) {
			return false;
		}
		nvalues++;
	}
	if (op_is(op, IR_OP_FLAGS_ALL) || op_is(op, IR_OP_FLAGS_C)) {
		(void)snprintf(expression, sizeof expression,
					   "eval_%s((uint32_t)%s, (uint32_t)%s, (uint32_t)%s, "
					   "(uint32_t)%s)",
					   op_is(op, IR_OP_FLAGS_ALL) ? "flags_all" : "flags_c",
					   values[0], values[1], values[2], values[3]);
		return print_put(&args[0], expression);
	}
	if (op_is(op, IR_OP_LOAD)) {
		(void)snprintf(expression, sizeof expression,
					   "eval_load_as(state, %d, %s, %llu)", width, values[0],
					   (unsigned long long)args[3].value);
		return args[3].kind == IR_ARG_LOAD && args[3].value < IR_LOADS &&
			   print_put(&args[1], expression);
	}
	if (op_is(op, IR_OP_PLACE)) {
		return print_put(&args[1], values[0]);
	}
	if (op_is(op, IR_OP_PEEK)) {
		(void)snprintf(expression, sizeof expression,
					   "eval_peek_as(state, %d, %s + 0x%llxu, %llu)", width,
					   values[0], (unsigned long long)args[3].value,
					   (unsigned long long)args[4].value);
		return print_put(&args[1], expression);
	}
	if (op_is(op, IR_OP_STORE)) {
		(void)printf("    eval_store(state, %s, %llu, %s);\n", values[1],
					 (unsigned long long)args[3].value, values[0]);
		return true;
	}
	if (op_is(op, IR_OP_GETENV)) {
		(void)snprintf(expression, sizeof expression,
					   "state->env[%llu] & eval_size_mask(%llu)",
					   (unsigned long long)args[1].value,
					   (unsigned long long)args[2].value);
		return print_put(&args[0], expression);
	}
	if (op_is(op, IR_OP_SETENV)) {
		(void)printf("    state->env[%llu] = (uint32_t)%s;\n",
					 (unsigned long long)args[0].value, values[0]);
		return true;
	}
	if (op_is(op, IR_OP_COUNT)) {
		(void)printf("    eval_charge(state, %llu);\n",
					 (unsigned long long)args[0].value);
		return true;
	}
	const char* name = semantics[op->code];
	if (!name || (width != 32 && width != 64)) {
		return false;
	}
	if (op_is(op, IR_OP_SETCOND) || op_is(op, IR_OP_MOVCOND)) {
		if (args[1].kind != IR_ARG_COND || cond >= IR_CONDS) {
			return false;
		}
		int used =
			snprintf(expression, sizeof expression, "sem_%s(%d, %llu, %s, %s",
					 name, width, cond, values[0], values[1]);
		if (op_is(op, IR_OP_MOVCOND)) {
			used += snprintf(expression + used, sizeof expression - used,
							 ", %s, %s", values[2], values[3]);
		}
		(void)snprintf(expression + used, sizeof expression - used, ")");
		return print_put(&args[2], expression);
	}
	int used =
		snprintf(expression, sizeof expression, "sem_%s(%d", name, width);
	for (int k = 0; k < nvalues; k++) {
		used += snprintf(expression + used, sizeof expression - used, ", %s",
						 values[k]);
	}
	for (int k = 1; k < op->n; k++) {
		if (args[k].kind == IR_ARG_NUMBER) {
			used += snprintf(expression + used, sizeof expression - used,
							 ", %llu", (unsigned long long)args[k].value);
		}
	}
	(void)snprintf(expression + used, sizeof expression - used, ")");
	return print_put(&args[1], expression);
}

static bool print_runner(const IrBlock* block, uint32_t kind, const char* side,
						 int index) {
	(void)printf("static void run_%s%d(EvalState* state) {\n", side, index);
	(void)printf("    eval_charge(state, %u);\n", block->icount);
	for (int at = 0; at < block->nop; at++) {
		const IrOp* op = &block->op[at];
		const IrArg* last = &op->args[op->n > 0 ? op->n - 1 : 0];
		char left[64], right[64];
		if (op_is(op, IR_OP_COVERS) || op_is(op, IR_OP_BUILT)) {
			continue;
		}
		if (op_is(op, IR_OP_INSN)) {
			(void)printf("    eval_insn(state, 0x%llxu, %llu);\n",
						 (unsigned long long)op->args[0].value,
						 (unsigned long long)op->args[1].value);
			continue;
		}
		if (op_is(op, IR_OP_LABEL)) {
			(void)printf("label_%llu:;\n", (unsigned long long)last->value);
		} else if (op_is(op, IR_OP_JUMP)) {
			(void)printf("    eval_exit(state, %u, 0x%llxu);\n    return;\n",
						 last->kind, (unsigned long long)last->value);
		} else if (op_is(op, IR_OP_LEAVE)) {
			(void)printf("    eval_leave(state, %u, 0x%xu);\n    return;\n",
						 kind, block->key >> 16);
		} else if (op_is(op, IR_OP_BR) || op_is(op, IR_OP_BRCOND)) {
			if (!label_later(block, at, last)) {
				return false;
			}
			if (op_is(op, IR_OP_BRCOND)) {
				if (op->args[1].kind != IR_ARG_COND ||
					op->args[1].value >= IR_CONDS ||
					!value_text(&op->args[2], left, sizeof left) ||
					!value_text(&op->args[3], right, sizeof right)) {
					return false;
				}
				(void)printf("    if (sem_cond(%d, %llu, %s, %s))\n",
							 (int)op->args[0].value,
							 (unsigned long long)op->args[1].value, left,
							 right);
			}
			(void)printf("        goto label_%llu;\n",
						 (unsigned long long)last->value);
		} else if (!print_op(op)) {
			(void)fprintf(stderr, "input: op %d at %d is not modelled\n",
						  (int)op->code, at);
			return false;
		}
	}
	(void)printf("}\n");
	return true;
}

static void raise_limits(const Ir* ir, int* temps, int* accesses, int* steps) {
	for (int index = 0; index < ir->nblock; index++) {
		const IrBlock* block = &ir->block[index];
		int count = 0, parts = 1;
		for (int at = 0; at < block->nop; at++) {
			const IrOp* op = &block->op[at];
			parts += op_is(op, IR_OP_COUNT);
			count += op_is(op, IR_OP_LOAD) || op_is(op, IR_OP_STORE) ||
					 op_is(op, IR_OP_PEEK);
			for (int k = 0; k < op->n; k++) {
				if (op->args[k].kind == IR_ARG_TEMP &&
					(int)op->args[k].value >= *temps) {
					*temps = (int)op->args[k].value + 1;
				}
			}
		}
		*accesses = count > *accesses ? count : *accesses;
		*steps = parts > *steps ? parts : *steps;
	}
}

static bool is_joined(const Ir* ir) {
	for (int index = 0; index < ir->nblock; index++) {
		if (block_has_op(&ir->block[index], IR_OP_COUNT)) {
			return true;
		}
	}
	return false;
}

static uint32_t key_kind(const Ir* ir) {
	return ir->addressing == IR_MARKED ? IR_ARG_MOVING_KEY : IR_ARG_KEY;
}

static bool print_blocks(const Ir* ir, const char* side) {
	for (int index = 0; index < ir->nblock; index++) {
		if (!print_runner(&ir->block[index], key_kind(ir), side, index)) {
			return false;
		}
	}
	return true;
}

int main(int argc, char** argv) {
	char error[512];
	const PassInfo* pass =
		argc == 3 || (argc == 4 && !strcmp(argv[3], "broken"))
			? pass_find(argv[1], strlen(argv[1]))
			: NULL;
	Ir* before = pass ? ir_read(argv[2], error, sizeof error) : NULL;
	Ir* after = before ? ir_read(argv[2], error, sizeof error) : NULL;
	if (!after) {
		(void)fprintf(stderr, "input: %s\n", pass ? error : "usage");
		return 1;
	}
	unsigned matches = 0;
	if (pass->kind != PASS_CHANGE ||
		!pass->run(after, &matches, error, sizeof error) || !matches ||
		after->nblock != before->nblock) {
		(void)fprintf(stderr, "input: %s changes nothing\n", argv[1]);
		return 1;
	}
	enum {
		ERROR_NOT_WANTED,
		ERROR_WANTED,
		ERROR_PLANTED
	} planting = argc == 3 ? ERROR_NOT_WANTED : ERROR_WANTED;
	for (int index = 0; planting == ERROR_WANTED && index < after->nblock;
		 index++) {
		if (spoil(&before->block[index], &after->block[index])) {
			planting = ERROR_PLANTED;
		}
	}
	if (planting == ERROR_WANTED) {
		(void)fprintf(stderr, "input: no op to spoil\n");
		return 1;
	}
	int temps = 1, accesses = 1, steps = 1;
	raise_limits(before, &temps, &accesses, &steps);
	raise_limits(after, &temps, &accesses, &steps);
	(void)printf(
		"#define INPUT_BLOCKS %d\n#define INPUT_STEPS %d\n"
		"#define INPUT_JOINED %d\n"
		"#define EVAL_TEMPS %d\n"
		"#define EVAL_ACCESSES %d\n#include \"proofs/eval.h\"\n",
		before->nblock, steps, is_joined(before), temps, accesses);
	if (!print_blocks(before, "before") || !print_blocks(after, "after")) {
		(void)fprintf(stderr, "input: a block cannot be modelled\n");
		return 1;
	}
	(void)printf(
		"static void run_block(int index, EvalState* old, EvalState* new) {\n");
	for (int index = 0; index < before->nblock; index++) {
		(void)printf(
			"    if (index == %d) {\n        run_before%d(old);\n"
			"        run_after%d(new);\n    }\n",
			index, index, index);
	}
	(void)printf(
		"}\n\nstatic void run_next(EvalState* state) {\n"
		"    uint32_t key = (uint32_t)state->exit.value;\n"
		"    assert(state->progress == EVAL_EXITED && state->exit.kind == "
		"%u);\n"
		"    state->progress = EVAL_RUNNING;\n",
		key_kind(before));
	for (int index = 0; index < before->nblock; index++) {
		(void)printf(
			"    %sif (key == 0x%xu) {\n        run_before%d(state);\n    }\n",
			index ? "else " : "", before->block[index].key, index);
	}
	(void)printf("}\n");
	ir_free(before);
	ir_free(after);
	return 0;
}
