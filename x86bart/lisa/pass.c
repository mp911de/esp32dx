#include "pass.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned facts(const IrOp* op) { return ir_forms[op->code].flags; }
bool op_is(const IrOp* op, IrOpcode code) { return op->code == code; }
bool op_real(const IrOp* op) { return !(facts(op) & IR_ANNOTATION); }

int op_width(const IrOp* op) {
	return (facts(op) & IR_SIZED) && op->n > 0 ? (int)op_width_arg(op)->value
											   : 0;
}

int op_bytes(const IrOp* op) {
	const IrArg* size = op_size_arg(op);
	return size->kind == IR_ARG_LOAD ? 1 << size->value / 2
									 : (int)size->value / 8;
}

const IrArg* op_dest(const IrOp* op) {
	int dest = ir_forms[op->code].dest;
	return dest >= 0 && dest < op->n ? &op->args[dest] : NULL;
}

static const IrArg* operand(const IrOp* op, char letter, int n) {
	const char* form = ir_forms[op->code].operands;
	for (int k = 0; form[k] && k < op->n; k++) {
		if (form[k] == letter && n-- == 0) {
			return &op->args[k];
		}
	}
	return NULL;
}

const IrArg* op_width_arg(const IrOp* op) { return operand(op, 'w', 0); }
const IrArg* op_cond(const IrOp* op) { return operand(op, 'c', 0); }
const IrArg* op_src(const IrOp* op) { return operand(op, 'v', 0); }
const IrArg* op_src2(const IrOp* op) { return operand(op, 'v', 1); }
const IrArg* op_true_value(const IrOp* op) { return operand(op, 'v', 2); }
const IrArg* op_false_value(const IrOp* op) { return operand(op, 'v', 3); }
const IrArg* op_store_value(const IrOp* op) { return operand(op, 'v', 0); }
const IrArg* op_pos(const IrOp* op) { return operand(op, 'u', 0); }
const IrArg* op_len(const IrOp* op) { return operand(op, 'u', 1); }
const IrArg* op_field(const IrOp* op) { return operand(op, 'f', 0); }
const IrArg* op_label(const IrOp* op) { return operand(op, 'L', 0); }
const IrArg* op_insn_address(const IrOp* op) { return operand(op, 'x', 0); }

const IrArg* op_addr(const IrOp* op) {
	return operand(op, 'v', op_is(op, IR_OP_STORE) ? 1 : 0);
}

const IrArg* op_size_arg(const IrOp* op) {
	const IrArg* size = operand(op, 'm', 0);
	return size ? size : operand(op, 'z', 0);
}

const IrArg* op_target(const IrOp* op) {
	const IrArg* label = operand(op, 'l', 0);
	return label ? label : operand(op, 'k', 0);
}

bool op_reads(const IrOp* op, const IrArg* value) {
	unsigned reads = ir_forms[op->code].reads;
	for (int i = 0; i < op->n; i++) {
		if ((reads >> i & 1) && same_arg(&op->args[i], value)) {
			return true;
		}
	}
	return false;
}

const IrArg* op_side(const IrOp* op, int side) {
	return side ? op_src2(op) : op_src(op);
}

const IrArg* op_other(const IrOp* op, int side) {
	return side ? op_src(op) : op_src2(op);
}

const IrArg* op_input(const IrOp* op, int n) {
	unsigned reads = ir_forms[op->code].reads;
	for (int k = 0; k < op->n; k++) {
		if (reads >> k & 1 && n-- == 0) {
			return &op->args[k];
		}
	}
	return NULL;
}

const IrArg* op_cc_dst(const IrOp* op) { return &op->args[1]; }
const IrArg* op_cc_src(const IrOp* op) { return &op->args[2]; }
const IrArg* op_cc_src2(const IrOp* op) { return &op->args[3]; }
const IrArg* op_cc_op(const IrOp* op) { return &op->args[4]; }

bool op_pure(const IrOp* op) { return facts(op) & IR_PURE; }

bool fusion_rule_accepts(int rule, bool ended, const IrOp* op) {
	if (ended) {
		return false;
	}
	if (op_pure(op)) {
		return true;
	}
	if (op_accesses_memory(op)) {
		return rule & 1;
	}
	return (rule & 2) && (op_is(op, IR_OP_BR) || op_is(op, IR_OP_BRCOND) ||
						  op_is(op, IR_OP_JUMP));
}
bool op_may_fault(const IrOp* op) { return facts(op) & IR_MAY_FAULT; }

const IrArg ir_regs[IR_REGS] = {
	{IR_EAX, IR_ARG_REG, 0},     {IR_ECX, IR_ARG_REG, 0},
	{IR_EDX, IR_ARG_REG, 0},     {IR_EBX, IR_ARG_REG, 0},
	{IR_ESP, IR_ARG_REG, 0},     {IR_EBP, IR_ARG_REG, 0},
	{IR_ESI, IR_ARG_REG, 0},     {IR_EDI, IR_ARG_REG, 0},
	{IR_EIP, IR_ARG_REG, 0},     {IR_CC_DST, IR_ARG_REG, 0},
	{IR_CC_SRC, IR_ARG_REG, 0},  {IR_CC_SRC2, IR_ARG_REG, 0},
	{IR_CC_OP, IR_ARG_REG, 0},   {IR_ES_BASE, IR_ARG_REG, 0},
	{IR_CS_BASE, IR_ARG_REG, 0}, {IR_SS_BASE, IR_ARG_REG, 0},
	{IR_DS_BASE, IR_ARG_REG, 0}, {IR_FS_BASE, IR_ARG_REG, 0},
	{IR_GS_BASE, IR_ARG_REG, 0}, {IR_OBJECT0, IR_ARG_REG, 0},
	{IR_OBJECT1, IR_ARG_REG, 0}, {IR_OBJECT2, IR_ARG_REG, 0},
	{IR_OBJECT3, IR_ARG_REG, 0}};

bool arg_is(const IrArg* a, IrArg b) {
	return a && a->kind == b.kind && a->value == b.value;
}

bool same_arg(const IrArg* a, const IrArg* b) {
	return a && b && a->kind == b->kind && a->value == b->value;
}

bool is_temp(const IrArg* value) { return value->kind == IR_ARG_TEMP; }

bool is_reg(const IrArg* value) { return value->kind == IR_ARG_REG; }

const IrArg* cond_inverse(const IrArg* c) {
	static const IrArg inverse[IR_CONDS] = {
		{IR_ALWAYS, IR_ARG_COND, 0}, {IR_NEVER, IR_ARG_COND, 0},
		{IR_NE, IR_ARG_COND, 0},     {IR_EQ, IR_ARG_COND, 0},
		{IR_GE, IR_ARG_COND, 0},     {IR_LT, IR_ARG_COND, 0},
		{IR_GT, IR_ARG_COND, 0},     {IR_LE, IR_ARG_COND, 0},
		{IR_GEU, IR_ARG_COND, 0},    {IR_LTU, IR_ARG_COND, 0},
		{IR_GTU, IR_ARG_COND, 0},    {IR_LEU, IR_ARG_COND, 0}};
	return c->kind == IR_ARG_COND && c->value < IR_CONDS ? &inverse[c->value]
														 : NULL;
}

bool is_immediate(const IrArg* value) {
	return value->kind == IR_ARG_CONST || value->kind == IR_ARG_WIDE ||
		   value->kind == IR_ARG_SELECTOR || value->kind == IR_ARG_PARAGRAPH;
}

bool is_const(const IrArg* arg, uint64_t* value) {
	if (arg->kind != IR_ARG_CONST && arg->kind != IR_ARG_WIDE) {
		return false;
	}
	*value = arg->value;
	return true;
}

bool equals(const IrArg* value, uint64_t want) {
	uint64_t v = 0;
	return is_const(value, &v) && v == want;
}

bool op_dest_is(const IrOp* op, const IrArg* value) {
	return same_arg(op_dest(op), value);
}

unsigned op_hidden_writes(const IrOp* op) {
	switch (op->code) {
		case IR_OP_COUNT:
			return 0;
		case IR_OP_DIV:
		case IR_OP_IDIV:
			return 1U << IR_EAX | 1U << IR_EDX;
		case IR_OP_AAM:
		case IR_OP_AAD:
			return 1U << IR_EAX | 1U << IR_CC_DST;
		case IR_OP_AAA:
		case IR_OP_AAS:
		case IR_OP_DAA:
		case IR_OP_DAS:
			return 1U << IR_EAX | 1U << IR_CC_SRC;
		case IR_OP_RCL:
		case IR_OP_RCR:
			return 1U << IR_CC_SRC;
		default:
			return op_names_its_writes(op) ? 0 : (1U << IR_REGS) - 1;
	}
}

int count_readers(const IrBlock* block, const IrArg* value, int from, int to) {
	int count = 0;
	for (int i = from; i < to && i < block->nop; i++) {
		count += op_reads(&block->op[i], value);
	}
	return count;
}

int next_real(const IrBlock* block, int at) {
	for (int i = at + 1; i < block->nop; i++) {
		if (op_real(&block->op[i])) {
			return i;
		}
	}
	return -1;
}

int find_prev_impure(const IrBlock* block, int at) {
	while (--at >= 0) {
		if (!op_pure(&block->op[at]) && !op_is(&block->op[at], IR_OP_INSN)) {
			return at;
		}
	}
	return -1;
}

bool straight_between(const IrBlock* block, int from, int to) {
	for (int i = from + 1; i < to; i++) {
		if (facts(&block->op[i]) & (IR_CONTROL | IR_MAY_FAULT | IR_STEPS)) {
			return false;
		}
	}
	return true;
}

bool is_only_use_on_straight_path(const IrBlock* block, int def, int use) {
	const IrArg* value = op_dest(&block->op[def]);
	if (def >= use || !value || !is_temp(value) ||
		!op_reads(&block->op[use], value)) {
		return false;
	}
	for (int i = 0; i < block->nop; i++) {
		if (i == def || i == use) {
			continue;
		}
		if (same_arg(op_dest(&block->op[i]), value) ||
			op_reads(&block->op[i], value)) {
			return false;
		}
	}
	return straight_between(block, def, use);
}

bool op_has_no_side_effects(const IrOp* op) {
	return op_is(op, IR_OP_INSN) || (facts(op) & (IR_PURE | IR_FLAGS_CALC));
}

bool unwritten_through_plain(const IrBlock* block, int from, int to,
							 const IrArg* value) {
	for (int i = from + 1; i < to; i++) {
		if (!op_has_no_side_effects(&block->op[i]) ||
			op_dest_is(&block->op[i], value)) {
			return false;
		}
	}
	return true;
}

bool op_names_its_writes(const IrOp* op) {
	return facts(op) & (IR_ANNOTATION | IR_PURE | IR_NAMED_WRITES);
}

bool unwritten_between(const IrBlock* block, int from, int to,
					   const IrArg* value) {
	if (value->kind == IR_ARG_SELECTOR || value->kind == IR_ARG_PARAGRAPH) {
		return false;
	}
	if (value->kind == IR_ARG_CONST || value->kind == IR_ARG_WIDE) {
		return true;
	}
	for (int i = from + 1; i < to; i++) {
		if (op_dest_is(&block->op[i], value) ||
			(is_reg(value) && !op_names_its_writes(&block->op[i]))) {
			return false;
		}
	}
	return true;
}

bool can_cross(const IrBlock* block, int at, int from, int to) {
	const IrOp* op = &block->op[at];
	const IrArg* dest = op_dest(op);
	if (!dest) {
		return false;
	}
	for (int i = from; i < to; i++) {
		const IrOp* crossed = &block->op[i];
		if (!op_real(crossed)) {
			continue;
		}
		if (!op_pure(crossed) || op_reads(crossed, dest) ||
			op_reads(op, op_dest(crossed)) ||
			same_arg(op_dest(crossed), dest)) {
			return false;
		}
	}
	return straight_between(block, from - 1, to);
}

bool stays_in_insn(const IrBlock* block, int at, int to) {
	const IrArg* dest = op_dest(&block->op[at]);
	if (!dest || !is_reg(dest)) {
		return true;
	}
	for (int i = at < to ? at : to; i <= at || i <= to; i++) {
		if (op_is(&block->op[i], IR_OP_INSN)) {
			return false;
		}
	}
	return true;
}

int find_only_reader(const IrBlock* block, int def) {
	const IrArg* value = op_dest(&block->op[def]);
	int use = value && is_temp(value) ? next_reader(block, def, value) : -1;
	return use >= 0 && is_only_use_on_straight_path(block, def, use) ? use : -1;
}

int next_reader(const IrBlock* block, int at, const IrArg* value) {
	while (++at < block->nop) {
		if (op_reads(&block->op[at], value)) {
			return at;
		}
	}
	return -1;
}

int find_last_writer(const IrBlock* block, int before, const IrArg* value) {
	while (--before >= 0) {
		if (op_dest_is(&block->op[before], value)) {
			return before;
		}
	}
	return -1;
}

int find_writer_through_plain(const IrBlock* block, int at,
							  const IrArg* value) {
	int def = find_last_writer(block, at, value);
	return def >= 0 && unwritten_through_plain(block, def, at, value) ? def
																	  : -1;
}

int find_writer_since_label(const IrBlock* block, int at, const IrArg* value) {
	for (at--; at >= 0 && !op_is(&block->op[at], IR_OP_LABEL); at--) {
		if (op_dest_is(&block->op[at], value)) {
			return at;
		}
	}
	return -1;
}

int find_writer_in_insn(const IrBlock* block, int at, const IrArg* value) {
	for (at--; at >= 0 && !op_is(&block->op[at], IR_OP_INSN); at--) {
		if (op_dest_is(&block->op[at], value)) {
			return at;
		}
	}
	return -1;
}

int find_fusion_partner(const IrBlock* block, int from) {
	const IrOp* first = &block->op[from];
	const IrArg* dest = op_dest(first);
	if (!dest) {
		return -1;
	}
	int to = from + 1;
	for (; to < block->nop && !op_reads(&block->op[to], dest); to++) {
		const IrOp* op = &block->op[to];
		if (op_is(op, IR_OP_LABEL) || (op_real(op) && !op_pure(op))) {
			return -1;
		}
		for (int k = 1; op_dest(op) && k < first->n; k++) {
			if (same_arg(op_dest(op), &first->args[k])) {
				return -1;
			}
		}
	}
	if (to == block->nop) {
		return -1;
	}
	if (is_only_use_on_straight_path(block, from, to)) {
		return to;
	}
	return is_reg(dest) && op_dest_is(&block->op[to], dest) ? to : -1;
}

int first_free_temp(const IrBlock* block, int count) {
	int top = -1;
	for (int i = 0; i < block->nop; i++) {
		for (int k = 0; k < block->op[i].n; k++) {
			const IrArg* operand = &block->op[i].args[k];
			if (is_temp(operand) && (int)operand->value > top) {
				top = (int)operand->value;
			}
		}
	}
	return top + 1 + count <= IR_MAX_TEMPS ? top + 1 : -1;
}

int first_free_label(const IrBlock* block, int count) {
	int free = 0;
	for (int at = 0; at < block->nop; at++) {
		const IrArg* label = op_label(&block->op[at]);
		if (label && (int)label->value >= free) {
			free = (int)label->value + 1;
		}
	}
	return free + count <= IR_MAX_LABELS ? free : NONE;
}

bool op_accesses_memory(const IrOp* op) { return facts(op) & IR_ACCESS; }

Address split_base_and_offset(const IrBlock* block, int at) {
	const IrArg* a = op_addr(&block->op[at]);
	Address whole = {a, 0, at};
	uint64_t constant = 0;
	if (!is_temp(a)) {
		return whole;
	}
	for (int i = at - 1; i >= 0; i--) {
		const IrOp* op = &block->op[i];
		if (!op_is(op, IR_OP_INSN) && !op_pure(op) && !op_accesses_memory(op)) {
			return whole;
		}
		if (!op_dest_is(op, a)) {
			continue;
		}
		if (!op_is(op, IR_OP_ADD) || op_width(op) != 32 ||
			same_arg(op_src(op), a) || !is_const(op_src2(op), &constant)) {
			return whole;
		}
		if (!is_temp_or_reg(op_src(op))) {
			return whole;
		}
		for (int k = i + 1; k < at; k++) {
			if (op_dest_is(&block->op[k], op_src(op))) {
				return whole;
			}
		}
		return (Address){op_src(op), (int32_t)(uint32_t)constant, i};
	}
	return whole;
}

static bool reject(char* error, size_t size, const IrBlock* block, int at) {
	if (at < 0) {
		(void)snprintf(error, size, "cannot rewrite block %08x", block->key);
	} else {
		(void)snprintf(error, size, "cannot rewrite block %08x at op %d",
					   block->key, at);
	}
	return false;
}

bool change_ops(Ir* ir, unsigned* matches, char* error, size_t size,
				int (*change)(Ir* ir, IrBlock* block, int at), Resume resume) {
	for (int i = 0; i < ir->nblock; i++) {
		IrBlock* block = &ir->block[i];
		if (block->kind != IR_CODE) {
			continue;
		}
		for (int at = 0; at < block->nop; at++) {
			int done = change(ir, block, at);
			if (done == CHANGE_FAILED) {
				return reject(error, size, block, at);
			}
			if (done == CHANGE_NONE) {
				continue;
			}
			++*matches;
			if (resume == RESUME_SAME) {
				at--;
			} else if (resume == RESUME_START) {
				at = -1;
			}
		}
	}
	return true;
}

bool sum_op_matches(const Ir* ir, unsigned* matches,
					unsigned (*match)(const IrBlock* block, int at)) {
	for (int i = 0; i < ir->nblock; i++) {
		const IrBlock* block = &ir->block[i];
		if (block->kind != IR_CODE) {
			continue;
		}
		for (int at = 0; at < block->nop; at++) {
			*matches += match(block, at);
		}
	}
	return true;
}

bool change_blocks(Ir* ir, unsigned* matches, char* error, size_t size,
				   int (*change)(Ir* ir, IrBlock* block)) {
	for (int i = 0; i < ir->nblock; i++) {
		IrBlock* block = &ir->block[i];
		if (block->kind != IR_CODE) {
			continue;
		}
		int count = change(ir, block);
		if (count == CHANGE_FAILED) {
			return reject(error, size, block, -1);
		}
		*matches += (unsigned)count;
	}
	return true;
}

bool sum_block_matches(const Ir* ir, unsigned* matches,
					   unsigned (*match)(const IrBlock* block)) {
	for (int i = 0; i < ir->nblock; i++) {
		if (ir->block[i].kind == IR_CODE) {
			*matches += match(&ir->block[i]);
		}
	}
	return true;
}

static bool shares_operand_with_earlier(const IrBlock* block, int from,
										int at) {
	const IrOp* op = &block->op[at];
	for (int i = from; i < at; i++) {
		for (int j = 0; op_real(&block->op[i]) && j < block->op[i].n; j++) {
			for (int k = 0; k < op->n; k++) {
				if ((is_temp(&op->args[k]) || is_reg(&op->args[k])) &&
					same_arg(&op->args[k], &block->op[i].args[j])) {
					return true;
				}
			}
		}
	}
	return false;
}

enum { RUN_NONE, RUN_OPEN, RUN_CLOSED };

unsigned count_greedy_fusions(const IrBlock* block, int max_length,
							  bool count_runs, bool independent) {
	unsigned count = 0;
	int length = 0, from = 0;
	unsigned alive = 0;
	int run = RUN_NONE;
	for (int j = 0; j < block->nop; j++) {
		const IrOp* op = &block->op[j];
		if (op_is(op, IR_OP_LABEL)) {
			run = RUN_NONE;
		}
		if (!op_real(op)) {
			continue;
		}
		unsigned left = 0;
		if (run != RUN_NONE && (!max_length || length < max_length) &&
			(!independent || !shares_operand_with_earlier(block, from, j))) {
			for (int rule = 0; rule < 4; rule++) {
				if (alive >> rule & 1 &&
					fusion_rule_accepts(rule, run == RUN_CLOSED, op)) {
					left |= 1u << rule;
				}
			}
		}
		if (left) {
			alive = left;
			if (++length == 2 || !count_runs) {
				count++;
			}
		} else {
			alive = 0;
			length = 1;
			from = j;
			for (int rule = 0; rule < 4; rule++) {
				if (fusion_rule_accepts(rule, false, op)) {
					alive |= 1u << rule;
				}
			}
		}
		run = op_pure(op) ? RUN_OPEN : RUN_CLOSED;
	}
	return count;
}

static bool is_overwritten(const IrBlock* block, int at) {
	const IrArg* value = op_dest(&block->op[at]);
	for (int i = at + 1; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		if (!op_has_no_side_effects(op) || op_reads(op, value)) {
			return false;
		}
		if (op_dest_is(op, value)) {
			return true;
		}
	}
	return false;
}

void remove_dead_writes(Ir* ir, unsigned* matches,
						bool (*wanted)(const IrOp* op)) {
	for (int i = 0; i < ir->nblock; i++) {
		IrBlock* block = &ir->block[i];
		if (block->kind != IR_CODE) {
			continue;
		}
		for (int j = block->nop - 1; j >= 0; j--) {
			if (!wanted(&block->op[j]) || !is_overwritten(block, j)) {
				continue;
			}
			op_remove(block, j);
			++*matches;
		}
	}
}

void op_remove(IrBlock* block, int at) {
	block->nop--;
	memmove(&block->op[at], &block->op[at + 1],
			(size_t)(block->nop - at) * sizeof *block->op);
}

void op_move(IrBlock* block, int from, int to) {
	IrOp op = block->op[from];
	if (from < to) {
		memmove(&block->op[from], &block->op[from + 1],
				(size_t)(to - from) * sizeof op);
	} else {
		memmove(&block->op[to + 1], &block->op[to],
				(size_t)(from - to) * sizeof op);
	}
	block->op[to] = op;
}

bool op_replace(Ir* ir, IrBlock* block, int at, IrOp op) {
	if (!ir_check_op(&op, ir->addressing, NULL, 0)) {
		return false;
	}
	block->op[at] = op;
	return true;
}

bool op_substitute(Ir* ir, IrBlock* block, int at, const IrArg* from,
				   const IrArg* to) {
	IrOp op = block->op[at];
	IrArg old = *from;
	for (int k = 0; k < op.n; k++) {
		if (same_arg(&op.args[k], &old)) {
			op.args[k] = *to;
		}
	}
	return op_replace(ir, block, at, op);
}

bool op_insert(Ir* ir, IrBlock* block, int at, IrOp op) {
	if (!ir_check_op(&op, ir->addressing, NULL, 0)) {
		return false;
	}
	if (block->nop == block->room) {
		IrOp* grown = realloc(
			block->op,
			(block->room = block->room ? block->room * 2 : 16) * sizeof op);
		if (!grown) {
			abort();
		}
		block->op = grown;
	}
	memmove(&block->op[at + 1], &block->op[at],
			(size_t)(block->nop - at) * sizeof op);
	block->op[at] = op;
	block->nop++;
	return true;
}

bool op_append(Ir* ir, IrBlock* block, IrOp op) {
	return op_insert(ir, block, block->nop, op);
}

unsigned count_real_ops(const Ir* ir) {
	unsigned count = 0;
	for (int i = 0; i < ir->nblock; i++) {
		for (int j = 0; j < ir->block[i].nop; j++) {
			count += op_real(&ir->block[i].op[j]);
		}
	}
	return count;
}

void* alloc_zeroed(size_t count, size_t size) {
	void* memory = calloc(count ? count : 1, size);
	if (!memory) {
		abort();
	}
	return memory;
}

bool is_temp_or_reg(const IrArg* value) {
	return is_temp(value) || is_reg(value);
}

bool is_flag_reg(const IrArg* arg) {
	return arg_is(arg, ARG_REG(IR_CC_DST)) || arg_is(arg, ARG_REG(IR_CC_SRC)) ||
		   arg_is(arg, ARG_REG(IR_CC_SRC2));
}

int op_extend_width(const IrOp* op) {
	if (op_is(op, IR_OP_ZEXT8) || op_is(op, IR_OP_SEXT8)) {
		return 8;
	}
	return op_is(op, IR_OP_ZEXT16) || op_is(op, IR_OP_SEXT16) ? 16 : 0;
}

bool is_plain_operand(const IrArg* value) {
	uint64_t constant = 0;
	return is_temp_or_reg(value) || is_const(value, &constant);
}

bool fits_imm12(const IrArg* value) {
	uint64_t v = 0;
	return is_const(value, &v) && (uint32_t)v + 0x800u < 0x1000u;
}

bool can_fuse_ops(const IrBlock* block, int first, int second) {
	if (!can_cross(block, first, first + 1, second)) {
		return false;
	}
	return same_arg(op_dest(&block->op[first]), op_dest(&block->op[second])) ||
		   is_only_use_on_straight_path(block, first, second);
}

bool block_jumps_to_itself(const IrBlock* block) {
	for (int k = 0; k < block->nop; k++) {
		if (op_is(&block->op[k], IR_OP_JUMP) &&
			(unsigned long)op_target(&block->op[k])->value == block->key) {
			return true;
		}
	}
	return false;
}

bool block_has_op(const IrBlock* block, IrOpcode code) {
	for (int k = 0; k < block->nop; k++) {
		if (op_is(&block->op[k], code)) {
			return true;
		}
	}
	return false;
}

bool replace_with_const(Ir* ir, IrBlock* block, int at, int w,
						const IrArg* dest, uint64_t value) {
	if (w == 32) {
		return op_replace(
			ir, block, at,
			OP(IR_OP_MOV, ARG_NUM(32), *dest, ARG_CONST((uint32_t)value)));
	}
	return op_replace(ir, block, at,
					  OP(IR_OP_MOV, ARG_NUM(64), *dest, ARG_WIDE(value)));
}

bool step_reaches_reg(const IrBlock* block, int at, const IrArg* reg) {
	const IrArg* dest = op_dest(&block->op[at]);
	if (same_arg(dest, reg)) {
		return true;
	}
	for (int k = at + 1; k < block->nop && !op_is(&block->op[k], IR_OP_LABEL);
		 k++) {
		const IrOp* op = &block->op[k];
		if (op_dest_is(op, reg)) {
			return (op_is(op, IR_OP_MOV) || op_is(op, IR_OP_DEPOSIT)) &&
				   op_reads(op, dest);
		}
		if (op_dest_is(op, dest)) {
			return false;
		}
	}
	return false;
}

bool is_reg_step(const IrBlock* block, int at, uint64_t* by) {
	const IrOp* op = &block->op[at];
	return (op_is(op, IR_OP_ADD) || op_is(op, IR_OP_SUB)) &&
		   is_reg(op_src(op)) && is_const(op_src2(op), by) && *by &&
		   step_reaches_reg(block, at, op_src(op));
}

bool reg_stepped_later(const IrBlock* block, int at, const IrArg* reg) {
	uint64_t by = 0;
	if (op_dest_is(&block->op[at], reg)) {
		return false;
	}
	for (int k = at + 1;
		 is_reg(reg) && k < block->nop && !op_is(&block->op[k], IR_OP_LABEL) &&
		 !op_may_fault(&block->op[k]);
		 k++) {
		if (is_reg_step(block, k, &by) &&
			same_arg(op_src(&block->op[k]), reg)) {
			return true;
		}
		if (op_dest_is(&block->op[k], reg)) {
			return false;
		}
	}
	return false;
}

bool has_fusible_opcodes(const IrOp* a, const IrOp* b) {
	static const IrOpcode pairs[][2] = {{IR_OP_SHL, IR_OP_ADD},
										{IR_OP_SHL, IR_OP_SHR},
										{IR_OP_ADD, IR_OP_LOAD},
										{IR_OP_ADD, IR_OP_STORE},
										{IR_OP_SETCOND, IR_OP_BRCOND}};
	if (op_is(b, IR_OP_STORE) && !same_arg(op_dest(a), op_addr(b))) {
		return false;
	}
	for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++) {
		if (op_is(a, pairs[i][0]) && op_is(b, pairs[i][1])) {
			return true;
		}
	}
	return false;
}

int next_insn_start(const IrBlock* block, int at) {
	for (at++; at < block->nop && !op_is(&block->op[at], IR_OP_INSN); at++) {
	}
	return at;
}

int find_flag_branch_in_next_insn(const IrBlock* block, int at) {
	const IrArg *result = op_dest(&block->op[at]), *copy = result;
	bool flags_stored = arg_is(result, ARG_REG(IR_CC_DST)), flags_used = false;
	enum { SAME_INSN, NEXT_INSN } insn = SAME_INSN;
	for (int i = at + 1; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		if (op_is(op, IR_OP_INSN)) {
			if (insn == NEXT_INSN) {
				return -1;
			}
			insn = NEXT_INSN;
		}
		const IrArg* dest = op_dest(op);
		if (insn == SAME_INSN && dest && arg_is(dest, ARG_REG(IR_CC_SRC2))) {
			return -1;
		}
		if (insn == SAME_INSN && op_is(op, IR_OP_MOV) &&
			(same_arg(op_src(op), result) || same_arg(op_src(op), copy))) {
			flags_stored |= arg_is(op_dest(op), ARG_REG(IR_CC_DST));
			if (is_reg(op_dest(op))) {
				copy = op_dest(op);
			}
		}
		flags_used |=
			insn == NEXT_INSN && (op_reads(op, result) || op_reads(op, copy) ||
								  op_reads(op, &ir_regs[IR_CC_DST]) ||
								  op_reads(op, &ir_regs[IR_CC_SRC]));
		if (op_is(op, IR_OP_BRCOND)) {
			return insn == NEXT_INSN && flags_stored && flags_used &&
						   straight_between(block, at, i)
					   ? i
					   : -1;
		}
	}
	return -1;
}

bool source_is_flags_all(const IrBlock* block, int at) {
	int def = find_writer_since_label(block, at, op_src(&block->op[at]));
	return def >= 0 && op_is(&block->op[def], IR_OP_FLAGS_ALL);
}

ResultSize find_flags_result_size(const IrBlock* block, int at, int* flags) {
	uint64_t cc_op = 0;
	const IrOp* op = &block->op[at];
	*flags = find_writer_since_label(block, at, op_src(op));
	if (*flags < 0 || !op_is(&block->op[*flags], IR_OP_FLAGS_ALL)) {
		return RESULT_NONE;
	}
	const IrOp* all = &block->op[*flags];
	const IrArg* result = op_cc_dst(all);
	if (!is_const(op_cc_op(all), &cc_op) || cc_op < CC_OP_MULB ||
		cc_op > CC_OP_BMILGQ || (!is_temp_or_reg(result))) {
		return RESULT_NONE;
	}
	if (same_arg(result, op_dest(all)) ||
		!unwritten_through_plain(block, *flags, at, result)) {
		return RESULT_NONE;
	}
	return (ResultSize)(RESULT_BYTE + ((cc_op - CC_OP_MULB) & 3));
}

int trace_to_base(const IrBlock* block, int at, const IrArg** value,
				  uint32_t* by) {
	uint64_t constant = 0;
	while (is_temp(*value)) {
		int def = find_writer_since_label(block, at, *value);
		if (def < 0) {
			return at;
		}
		const IrOp* op = &block->op[def];
		bool add = op_is(op, IR_OP_ADD) && is_const(op_src2(op), &constant);
		if (!add && !op_is(op, IR_OP_MOV)) {
			return at;
		}
		if (add) {
			*by += (uint32_t)constant;
		}
		*value = op_src(op);
		at = def;
	}
	return at;
}

bool add_known_address_difference(const IrBlock* block, int i, const IrArg* x,
								  int j, const IrArg* y, uint32_t* by) {
	uint32_t left = 0, right = 0;
	i = trace_to_base(block, i, &x, &left);
	j = trace_to_base(block, j, &y, &right);
	*by += right - left;
	if (!is_temp(x) || !is_temp(y)) {
		if (!same_arg(x, y)) {
			return false;
		}
		for (int k = i; k < j; k++) {
			if (op_dest_is(&block->op[k], x)) {
				return false;
			}
		}
		return true;
	}
	int p = find_writer_since_label(block, i, x),
		q = find_writer_since_label(block, j, y);
	if (p < 0 || q < 0) {
		return false;
	}
	if (p == q) {
		return true;
	}
	const IrOp *first = &block->op[p], *second = &block->op[q];
	if (!op_pure(first) || !op_is(second, first->code) ||
		first->n != second->n) {
		return false;
	}
	for (int k = 0; k < first->n; k++) {
		if (&first->args[k] == op_dest(first)) {
			continue;
		}
		bool value = is_temp_or_reg(&first->args[k]);
		if (value ? !add_known_address_difference(block, p, &first->args[k], q,
												  &second->args[k], by)
				  : !same_arg(&first->args[k], &second->args[k])) {
			return false;
		}
	}
	return true;
}

bool get_offsets_from_shared_base(const IrBlock* block, int first, int second,
								  int64_t* low, int64_t* high) {
	const IrOp *one = &block->op[first], *two = &block->op[second];
	Address x = split_base_and_offset(block, first),
			y = split_base_and_offset(block, second);
	if (!same_arg(x.base, y.base) || (!is_temp_or_reg(x.base))) {
		return false;
	}
	if (op_dest(one) && (same_arg(op_dest(one), op_dest(two)) ||
						 same_arg(op_dest(one), x.base))) {
		return false;
	}
	for (int k = (x.from < y.from ? x.from : y.from) + 1; k < second; k++) {
		if (op_dest(&block->op[k]) &&
			same_arg(op_dest(&block->op[k]), x.base)) {
			return false;
		}
	}
	*low = x.offset;
	*high = y.offset;
	return true;
}

int find_next_same_op(const IrBlock* block, int at, bool independent) {
	const IrOp* first = &block->op[at];
	const IrArg* dest = op_dest(first);
	for (int i = at + 1; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		if (op_is(op, IR_OP_INSN)) {
			continue;
		}
		if (op_is(op, first->code)) {
			return i;
		}
		if (!op_pure(op) || !is_temp(op_dest(op))) {
			return -1;
		}
		if (independent &&
			(op_reads(first, op_dest(op)) ||
			 (dest && (op_reads(op, dest) || same_arg(op_dest(op), dest))))) {
			return -1;
		}
	}
	return -1;
}

bool is_load32(const IrOp* op, bool rmw) {
	return op_is(op, IR_OP_LOAD) && (rmw || op->n == 4) && op_width(op) == 32 &&
		   (arg_is(op_size_arg(op), ARG_LOAD(IR_32U)) ||
			arg_is(op_size_arg(op), ARG_LOAD(IR_32S)));
}

bool is_access32(const IrOp* op) {
	if (op_is(op, IR_OP_STORE)) {
		return arg_is(op_size_arg(op), ARG_NUM(32));
	}
	return arg_is(op_size_arg(op), ARG_LOAD(IR_32S)) ||
		   (arg_is(op_size_arg(op), ARG_LOAD(IR_32U)) && op_width(op) == 32);
}

bool is_flags_word(const IrBlock* block, int at, const IrArg* value) {
	int def = find_writer_through_plain(block, at, value);
	return arg_is(value, ARG_REG(IR_CC_SRC)) ||
		   (def >= 0 && op_is(&block->op[def], IR_OP_FLAGS_ALL));
}

bool is_access32_pair(const IrOp* first, const IrOp* second) {
	return is_access32(first) && is_access32(second) &&
		   same_arg(op_size_arg(first), op_size_arg(second)) &&
		   same_arg(op_width_arg(first), op_width_arg(second));
}

bool get_and_mask(const IrOp* op, uint64_t* mask) {
	if (op_is(op, IR_OP_ZEXT8)) {
		*mask = 0xff;
		return true;
	}
	return op_is(op, IR_OP_AND) && is_const(op_src2(op), mask);
}

bool is_max_select(const IrOp* op, const IrArg* t, const IrArg* a) {
	if (!op_is(op, IR_OP_MOVCOND)) {
		return false;
	}
	bool up = arg_is(op_cond(op), ARG_COND(IR_GT)) ||
			  arg_is(op_cond(op), ARG_COND(IR_GE)),
		 down = arg_is(op_cond(op), ARG_COND(IR_LT)) ||
				arg_is(op_cond(op), ARG_COND(IR_LE));
	if (!up && !down) {
		return false;
	}
	const IrArg *left = op_src(op), *right = op_src2(op),
				*yes = op_true_value(op), *no = op_false_value(op);
	if (!(same_arg(left, t) && same_arg(right, a)) &&
		!(same_arg(left, a) && same_arg(right, t))) {
		return false;
	}
	return up ? same_arg(yes, left) && same_arg(no, right)
			  : same_arg(yes, right) && same_arg(no, left);
}

int live_flag_operands(uint64_t cc_op) {
	if (cc_op == CC_OP_EFLAGS) {
		return FLAG_OPERAND_SRC;
	}
	if (cc_op == CC_OP_CLR) {
		return 0;
	}
	if (cc_op == CC_OP_ADCX) {
		return FLAG_OPERAND_DST | FLAG_OPERAND_SRC;
	}
	if (cc_op < CC_OP_MULB || cc_op > CC_OP_SARQ ||
		((cc_op - CC_OP_MULB) & 3) == 3) {
		return FLAG_OPERAND_DST | FLAG_OPERAND_SRC | FLAG_OPERAND_SRC2;
	}
	if (cc_op >= CC_OP_LOGICB && cc_op <= CC_OP_LOGICL) {
		return FLAG_OPERAND_DST;
	}
	if ((cc_op >= CC_OP_ADCB && cc_op <= CC_OP_ADCL) ||
		(cc_op >= CC_OP_SBBB && cc_op <= CC_OP_SBBL)) {
		return FLAG_OPERAND_DST | FLAG_OPERAND_SRC | FLAG_OPERAND_SRC2;
	}
	return FLAG_OPERAND_DST | FLAG_OPERAND_SRC;
}

bool unwritten_through_plain_except(const IrBlock* block, int from, int to,
									int gone, int also, const IrArg* value) {
	for (int i = from + 1; i < to; i++) {
		if (i != gone && i != also &&
			(!op_has_no_side_effects(&block->op[i]) ||
			 op_dest_is(&block->op[i], value))) {
			return false;
		}
	}
	return true;
}

bool branches_backward(const IrBlock* block, int at, int branch) {
	const IrOp* op = &block->op[branch];
	bool jumps = op_is(op, IR_OP_BR) || op_is(op, IR_OP_BRCOND);
	for (int i = 0; jumps && i <= at; i++) {
		if (op_is(&block->op[i], IR_OP_LABEL) &&
			same_arg(op_label(&block->op[i]), op_target(op))) {
			return true;
		}
	}
	return false;
}

bool only_branches_forward(const IrBlock* block) {
	for (int at = 0; at < block->nop; at++) {
		if (branches_backward(block, at, at)) {
			return false;
		}
	}
	return true;
}

int find_label(const IrBlock* block, const IrArg* label) {
	for (int at = 0; at < block->nop; at++) {
		if (op_is(&block->op[at], IR_OP_LABEL) &&
			same_arg(op_label(&block->op[at]), label)) {
			return at;
		}
	}
	return -1;
}

int find_block(const Ir* ir, uint32_t key) {
	int low = 0, high = ir->nblock - 1;
	while (low <= high) {
		int middle = (low + high) / 2;
		if (ir->block[middle].key == key) {
			return middle;
		}
		if (ir->block[middle].key < key) {
			low = middle + 1;
		} else {
			high = middle - 1;
		}
	}
	return NONE;
}

IrArg program_key(const Ir* ir, uint32_t key) {
	return ARG(ir->addressing == IR_MARKED ? IR_ARG_MOVING_KEY : IR_ARG_KEY,
			   key);
}

int slot_of(const IrArg* arg) {
	return is_temp(arg) ? SLOT_TEMPS + (int)arg->value : (int)arg->value;
}

bool op_only_computes_dest(const IrOp* op) {
	return (facts(op) & (IR_PURE | IR_FLAGS_CALC)) || op_is(op, IR_OP_GETENV);
}

bool op_is_branch(const IrOp* op) {
	return op_is(op, IR_OP_BR) || op_is(op, IR_OP_BRCOND);
}

bool op_ends_flow(const IrOp* op) {
	return op_is(op, IR_OP_BR) || op_is(op, IR_OP_JUMP) ||
		   op_is(op, IR_OP_LEAVE);
}

bool has_no_other_reader(const IrBlock* block, int def, int use) {
	const IrArg* value = op_dest(&block->op[def]);
	bool open = true;
	if (!is_temp(value)) {
		return false;
	}
	for (int i = def + 1; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		if ((i != use && op_reads(op, value)) ||
			branches_backward(block, def, i)) {
			return false;
		}
		if (open && op_dest_is(op, value)) {
			return true;
		}
		if (op_is(op, IR_OP_LABEL) || op_is(op, IR_OP_BR) ||
			op_is(op, IR_OP_BRCOND)) {
			open = false;
		}
	}
	return true;
}

bool get_written_bits(const IrOp* op, int* pos, int* len) {
	*pos = 0;
	*len = 32;
	if (op_width(op) != 32 || !is_reg(op_dest(op))) {
		return false;
	}
	if (op_is(op, IR_OP_MOV)) {
		return true;
	}
	if (!op_is(op, IR_OP_DEPOSIT) || !same_arg(op_dest(op), op_src(op)) ||
		same_arg(op_dest(op), op_src2(op))) {
		return false;
	}
	*pos = (int)op_pos(op)->value;
	*len = (int)op_len(op)->value;
	return true;
}

bool written_bits_are_dead(const IrBlock* block, int at, int reader) {
	const IrArg* reg = op_dest(&block->op[at]);
	int pos = 0, len = 0, p = 0, n = 0;
	if (!get_written_bits(&block->op[at], &pos, &len)) {
		return false;
	}
	for (int i = at + 1;
		 i < block->nop && op_has_no_side_effects(&block->op[i]); i++) {
		const IrOp* op = &block->op[i];
		bool reads = i != reader && op_reads(op, reg);
		if (op_dest_is(op, reg) &&
			(!reads ||
			 (op_is(op, IR_OP_DEPOSIT) && get_written_bits(op, &p, &n) &&
			  p <= pos && p + n >= pos + len))) {
			return true;
		}
		if (reads) {
			return false;
		}
	}
	return false;
}

bool readers_use_low_bits(const IrBlock* block, int at, int len) {
	const IrArg* value = op_dest(&block->op[at]);
	bool open = true;
	for (int i = at + 1; len < 32 && i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		if (branches_backward(block, at, i)) {
			return false;
		}
		if (op_reads(op, value)) {
			bool flags = op_is(op, IR_OP_FLAGS_ALL) || op_is(op, IR_OP_FLAGS_C);
			bool store = op_is(op, IR_OP_DEPOSIT) &&
						 !same_arg(op_src(op), value) &&
						 (int)op_len(op)->value <= len;
			bool word = len == 16 && op_extend_width(op) == 16;
			bool byte = op_extend_width(op) == 8;
			bool result = is_temp(value) && op_is(op, IR_OP_MOV) &&
						  arg_is(op_dest(op), ARG_REG(IR_CC_DST)) &&
						  readers_use_low_bits(block, i, len);
			if (!flags && !store && !word && !byte && !result) {
				return false;
			}
		}
		if (open && op_dest_is(op, value)) {
			return true;
		}
		if (op_is(op, IR_OP_LABEL) || op_is(op, IR_OP_BR) ||
			op_is(op, IR_OP_BRCOND)) {
			open = false;
		}
	}
	return true;
}

const IrArg* flag_source(const IrBlock* block, int at, const IrArg* value) {
	uint64_t k = 0;
	int def = is_reg(value) ? find_writer_through_plain(block, at, value) : -1;
	if (def < 0 || !(value->value >= IR_CC_DST && value->value <= IR_CC_OP) ||
		!op_is(&block->op[def], IR_OP_MOV) || op_width(&block->op[def]) != 32) {
		return value;
	}
	const IrArg* from = op_src(&block->op[def]);
	if (is_immediate(from)) {
		return is_const(from, &k) ? from : value;
	}
	return unwritten_through_plain(block, def, at, from) ? from : value;
}

int find_reader_through_plain(const IrBlock* block, int at,
							  const IrArg* value) {
	for (int i = at + 1;
		 i < block->nop && op_has_no_side_effects(&block->op[i]); i++) {
		if (op_reads(&block->op[i], value)) {
			return i;
		}
		if (op_dest_is(&block->op[i], value)) {
			return -1;
		}
	}
	return -1;
}

int find_zero_extend_of(const IrBlock* block, int at, const IrArg* reg,
						int pos) {
	for (int i = at + 1;
		 i < block->nop && op_has_no_side_effects(&block->op[i]); i++) {
		const IrOp* op = &block->op[i];
		if (op_reads(op, reg) && op_width(op) == 32) {
			if (!pos && op_is(op, IR_OP_ZEXT8)) {
				return i;
			}
			if (pos == 8 && op_is(op, IR_OP_EXTRACT) &&
				arg_is(op_pos(op), ARG_NUM(8)) &&
				arg_is(op_len(op), ARG_NUM(8))) {
				return i;
			}
		}
		if (op_dest_is(op, reg)) {
			return -1;
		}
	}
	return -1;
}

int find_base_update(const IrBlock* block, const IrArg* base, int after) {
	for (int i = after + 1; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		const IrArg* dest = op_dest(op);
		if (!dest || !same_arg(dest, base)) {
			continue;
		}
		return op_is(op, IR_OP_ADD) && op_width(op) == 32 &&
					   same_arg(op_src(op), base) && fits_imm12(op_src2(op))
				   ? i
				   : -1;
	}
	return -1;
}

bool result_feeds_address(const IrBlock* block, int i, int j) {
	const IrArg* tag[64];
	int n = 0;
	tag[n++] = op_dest(&block->op[i]);
	for (int k = i + 1; k < j; k++) {
		const IrOp* op = &block->op[k];
		const IrArg* dest = op_dest(op);
		bool hit = false;
		if (!dest) {
			continue;
		}
		for (int t = 0; t < n; t++) {
			hit |= op_reads(op, tag[t]);
		}
		for (int t = 0; t < n; t++) {
			if (same_arg(tag[t], dest)) {
				tag[t--] = tag[--n];
			}
		}
		if (hit && n == 64) {
			return true;
		}
		if (hit) {
			tag[n++] = dest;
		}
	}
	for (int t = 0; t < n; t++) {
		if (same_arg(tag[t], op_addr(&block->op[j]))) {
			return true;
		}
	}
	return false;
}

bool replace_dest(Ir* ir, IrBlock* block, int at, const IrArg* to) {
	IrOp op = block->op[at];
	op.args[op_dest(&block->op[at]) - block->op[at].args] = *to;
	return op_replace(ir, block, at, op);
}
