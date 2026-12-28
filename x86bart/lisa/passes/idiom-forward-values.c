#include <stdlib.h>
#include <string.h>

#include "../pass.h"

enum { VN_BITS = IR_OPS, VN_IMMEDIATE, VN_UNKNOWN };

enum {
	VN_PARTS = 6,
	SLOT_FIELDS = SLOTS,
	VALUE_SLOTS = SLOT_FIELDS + IR_FIELDS
};

typedef struct {
	int kind, width, bits;
	uint64_t part[VN_PARTS];
} Value;

typedef enum { DEF_NOT_WANTED, DEF_WANTED } DefState;

typedef enum { WORD_WITHOUT_BOUNDS, WORD_WITH_BOUNDS } WordState;

typedef enum { UNREACHABLE, REACHABLE } Reach;

typedef struct {
	int value[VALUE_SLOTS], since[VALUE_SLOTS], *def, defs;
	WordState word_state;
	int bounded_word;
	int64_t low, high;
} State;

typedef struct {
	uint64_t label;
	State* state;
} Arrival;

typedef struct {
	Ir* ir;
	IrBlock* block;
	Value* value;
	int *bucket, values, room, buckets;
	Arrival* arrival;
	int arrivals;
	Reach reach;
	State* now;
	DefState* def_state;
	int clock;
	unsigned matches;
} Walk;

static uint64_t low_mask(int bits) {
	return bits >= 64 ? ~0ULL : (1ULL << bits) - 1;
}

static uint64_t vn_hash(const Value* value) {
	uint64_t mix = (uint64_t)value->kind * 31 + (uint64_t)value->width;
	for (int k = 0; k < VN_PARTS; k++) {
		mix = (mix ^ value->part[k]) * 0x9e3779b97f4a7c15ULL;
		mix ^= mix >> 29;
	}
	return mix;
}

static void vn_add_to_buckets(Walk* walk, int id) {
	uint64_t mask = (uint64_t)walk->buckets - 1;
	uint64_t at = vn_hash(&walk->value[id]) & mask;
	while (walk->bucket[at]) {
		at = (at + 1) & mask;
	}
	walk->bucket[at] = id + 1;
}

static int vn_intern(Walk* walk, Value value) {
	uint64_t mask = (uint64_t)walk->buckets - 1;
	for (uint64_t at = vn_hash(&value) & mask; walk->bucket[at];
		 at = (at + 1) & mask) {
		const Value* known = &walk->value[walk->bucket[at] - 1];
		if (known->kind == value.kind && known->width == value.width &&
			!memcmp(known->part, value.part, sizeof value.part)) {
			return walk->bucket[at] - 1;
		}
	}
	if (walk->values == walk->room) {
		Value* grown = alloc_zeroed((size_t)walk->room * 2, sizeof *grown);
		memcpy(grown, walk->value, (size_t)walk->room * sizeof *grown);
		free(walk->value);
		walk->value = grown;
		walk->room *= 2;
		walk->buckets *= 2;
		free(walk->bucket);
		walk->bucket =
			alloc_zeroed((size_t)walk->buckets, sizeof *walk->bucket);
		for (int id = 0; id < walk->values; id++) {
			vn_add_to_buckets(walk, id);
		}
	}
	walk->value[walk->values] = value;
	vn_add_to_buckets(walk, walk->values);
	return walk->values++;
}

static int vn_unknown(Walk* walk, int bits) {
	return vn_intern(walk, (Value){.kind = VN_UNKNOWN,
								   .bits = bits,
								   .part = {(uint64_t)walk->values}});
}

static int vn_const(Walk* walk, uint64_t value) {
	int bits = 0;
	while (value & ~low_mask(bits)) {
		bits++;
	}
	return vn_intern(walk, (Value){.kind = VN_IMMEDIATE,
								   .bits = bits,
								   .part = {IR_ARG_CONST, value}});
}

static bool vn_is_const(const Walk* walk, int id, uint64_t* value) {
	const Value* known = &walk->value[id];
	*value = known->part[1];
	return known->kind == VN_IMMEDIATE && known->part[0] == IR_ARG_CONST;
}

static bool vn_is_sum(const Walk* walk, int id) {
	return walk->value[id].kind == IR_OP_ADD && walk->value[id].width == 32;
}

static int vn_split_offset(const Walk* walk, int id, uint32_t* offset) {
	uint64_t constant = 0;
	*offset = 0;
	if (vn_is_sum(walk, id) &&
		vn_is_const(walk, (int)walk->value[id].part[1], &constant)) {
		*offset = (uint32_t)constant;
		return (int)walk->value[id].part[0];
	}
	return id;
}

static int vn_intern_add(Walk* walk, int left, int right) {
	return vn_intern(walk, (Value){.kind = IR_OP_ADD,
								   .width = 32,
								   .bits = 32,
								   .part = {(uint64_t)left, (uint64_t)right}});
}

static int vn_sum(Walk* walk, int left, int right) {
	uint64_t a = 0, b = 0;
	uint32_t more = 0, offset = 0;
	if (vn_is_const(walk, left, &a)) {
		int swap = left;
		left = right;
		right = swap;
	}
	left = vn_split_offset(walk, left, &offset);
	if (!vn_is_const(walk, right, &b)) {
		right = vn_split_offset(walk, right, &more);
		int first = left < right ? left : right;
		left = vn_intern_add(walk, first, first == left ? right : left);
	} else if (vn_is_const(walk, left, &a)) {
		return vn_const(walk, (uint32_t)(a + b));
	}
	offset += more + (uint32_t)b;
	return offset ? vn_intern_add(walk, left, vn_const(walk, offset)) : left;
}

static int vn_simplify_for_low_bits(Walk* walk, int id, int len) {
	for (;;) {
		Value value = walk->value[id];
		int inner = (int)value.part[0];
		if (value.kind == IR_OP_DEPOSIT && value.width == 32) {
			int pos = (int)value.part[2], size = (int)value.part[3];
			if (pos >= len) {
				id = inner;
			} else if (!pos && size >= len) {
				id = (int)value.part[1];
			} else {
				return id;
			}
		} else if (value.kind == VN_BITS && !value.part[1] &&
				   (int)value.part[2] >= len) {
			id = inner;
		} else if (vn_is_sum(walk, id)) {
			int left = vn_simplify_for_low_bits(walk, inner, len),
				right = vn_simplify_for_low_bits(walk, (int)value.part[1], len);
			return left == inner && right == (int)value.part[1]
					   ? id
					   : vn_sum(walk, left, right);
		} else {
			return id;
		}
	}
}

static bool vn_stays_in_word(const Walk* walk, int base, uint32_t offset) {
	const State* now = walk->now;
	return now->word_state == WORD_WITH_BOUNDS &&
		   (int)walk->value[now->bounded_word].part[0] == base &&
		   now->low + (int32_t)offset >= 0 &&
		   now->high + (int32_t)offset <= 0xffff;
}

static int vn_bits(Walk* walk, int id, int pos, int len) {
	uint64_t constant = 0;
	uint32_t offset = 0;
	for (;;) {
		Value value = walk->value[id];
		if (vn_is_const(walk, id, &constant)) {
			return vn_const(walk, constant >> pos & low_mask(len));
		}
		if (pos >= value.bits) {
			return vn_const(walk, 0);
		}
		if (!pos) {
			int low = vn_simplify_for_low_bits(walk, id, len);
			if (low != id) {
				id = low;
				continue;
			}
			if (value.bits <= len) {
				return id;
			}
			if (len == 16 &&
				vn_stays_in_word(walk, vn_split_offset(walk, id, &offset),
								 offset)) {
				return vn_sum(walk, walk->now->bounded_word,
							  vn_const(walk, offset));
			}
		}
		if (value.kind == IR_OP_DEPOSIT && value.width == 32) {
			int from = (int)value.part[2], size = (int)value.part[3];
			if (pos >= from && pos + len <= from + size) {
				id = (int)value.part[1];
				pos -= from;
				continue;
			}
			if (pos + len <= from || pos >= from + size) {
				id = (int)value.part[0];
				continue;
			}
		} else if (value.kind == VN_BITS && pos + len <= (int)value.part[2]) {
			id = (int)value.part[0];
			pos += (int)value.part[1];
			continue;
		}
		return vn_intern(walk, (Value){.kind = VN_BITS,
									   .width = 32,
									   .bits = len,
									   .part = {(uint64_t)id, (uint64_t)pos,
												(uint64_t)len}});
	}
}

static int vn_deposit(Walk* walk, int base, int from, int pos, int len) {
	uint64_t a = 0, b = 0;
	uint32_t old = 0, new = 0;
	int word = vn_simplify_for_low_bits(walk, from, len),
		part = vn_bits(walk, from, 0, len);
	if (!pos && len == 16 &&
		vn_split_offset(walk, base, &old) ==
			vn_split_offset(walk, word, &new) &&
		vn_stays_in_word(walk, vn_split_offset(walk, base, &old), old) &&
		vn_stays_in_word(walk, vn_split_offset(walk, word, &new), new)) {
		return word;
	}
	for (;;) {
		Value value = walk->value[base];
		if (vn_bits(walk, base, pos, len) == part) {
			return base;
		}
		if (value.kind != IR_OP_DEPOSIT || value.width != 32 ||
			(int)value.part[2] < pos ||
			(int)(value.part[2] + value.part[3]) > pos + len) {
			break;
		}
		base = (int)value.part[0];
	}
	if (vn_is_const(walk, base, &a) && vn_is_const(walk, part, &b)) {
		return vn_const(walk, (a & ~(low_mask(len) << pos)) | b << pos);
	}
	int top = walk->value[base].bits;
	return vn_intern(walk, (Value){.kind = IR_OP_DEPOSIT,
								   .width = 32,
								   .bits = top > pos + len ? top : pos + len,
								   .part = {(uint64_t)base, (uint64_t)word,
											(uint64_t)pos, (uint64_t)len}});
}

static IrArg slot_arg(int slot) {
	return slot >= SLOT_TEMPS ? ARG_TEMP(slot - SLOT_TEMPS, 0) : ARG_REG(slot);
}

static int vn_of_arg(Walk* walk, const IrArg* arg) {
	if (is_temp_or_reg(arg)) {
		return walk->now->value[slot_of(arg)];
	}
	if (arg->kind == IR_ARG_CONST) {
		return vn_const(walk, arg->value);
	}
	return vn_intern(walk, (Value){.kind = VN_IMMEDIATE,
								   .bits = 64,
								   .part = {arg->kind, arg->value}});
}

static bool is_wide(const IrOp* op) {
	for (int k = 0; k < op->n; k++) {
		if (op->args[k].wide || op->args[k].kind == IR_ARG_WIDE) {
			return true;
		}
	}
	return op_width(op) == 64;
}

static int vn_intern_op(Walk* walk, const IrOp* op) {
	Value value = {.kind = (int)op->code,
				   .width = op_width(op),
				   .bits = is_wide(op) ? 64 : 32};
	int count = 0;
	for (int k = 0; k < op->n; k++) {
		if (&op->args[k] == op_dest(op) || &op->args[k] == op_width_arg(op)) {
			continue;
		}
		value.part[count++] = ir_forms[op->code].reads >> k & 1
								  ? (uint64_t)vn_of_arg(walk, &op->args[k])
								  : op->args[k].value;
	}
	if (op_is(op, IR_OP_SETCOND)) {
		value.bits = 1;
	}
	return vn_intern(walk, value);
}

static int vn_of_op(Walk* walk, const IrOp* op) {
	uint64_t constant = 0;
	if (op_is(op, IR_OP_GETENV)) {
		return vn_bits(walk,
					   walk->now->value[SLOT_FIELDS + (int)op_field(op)->value],
					   0, (int)op->args[2].value);
	}
	if (is_wide(op)) {
		return vn_intern_op(walk, op);
	}
	int first = op_src(op) ? vn_of_arg(walk, op_src(op)) : NONE,
		second = op_src2(op) ? vn_of_arg(walk, op_src2(op)) : NONE;
	switch (op->code) {
		case IR_OP_MOV:
			return first;
		case IR_OP_ADD:
			return vn_sum(walk, first, second);
		case IR_OP_SUB:
			return vn_is_const(walk, second, &constant)
					   ? vn_sum(walk, first,
								vn_const(walk, (uint32_t)-constant))
					   : vn_intern_op(walk, op);
		case IR_OP_AND:
			if (vn_is_const(walk, second, &constant) && constant &&
				!(constant & (constant + 1))) {
				return vn_bits(walk, first, 0, walk->value[second].bits);
			}
			return vn_intern_op(walk, op);
		case IR_OP_ZEXT8:
			return vn_bits(walk, first, 0, 8);
		case IR_OP_ZEXT16:
			return vn_bits(walk, first, 0, 16);
		case IR_OP_EXTRACT:
			return vn_bits(walk, first, (int)op_pos(op)->value,
						   (int)op_len(op)->value);
		case IR_OP_DEPOSIT:
			return vn_deposit(walk, first, second, (int)op_pos(op)->value,
							  (int)op_len(op)->value);
		default:
			return vn_intern_op(walk, op);
	}
}

static int vn_holder(const Walk* walk, int id) {
	int best = NONE;
	for (int slot = 0; slot < SLOTS; slot++) {
		if (walk->now->value[slot] == id &&
			(best < 0 || walk->now->since[slot] < walk->now->since[best])) {
			best = slot;
		}
	}
	return best;
}

static void vn_set_slot(Walk* walk, int slot, int id) {
	walk->now->value[slot] = id;
	walk->now->since[slot] = ++walk->clock;
}

static void vn_forget_registers_and_fields(Walk* walk, unsigned registers) {
	for (int slot = 0; slot < IR_REGS; slot++) {
		if (registers >> slot & 1) {
			vn_set_slot(walk, slot, vn_unknown(walk, 32));
		}
	}
	for (int slot = SLOT_FIELDS;
		 registers == (1U << IR_REGS) - 1 && slot < VALUE_SLOTS; slot++) {
		vn_set_slot(walk, slot, vn_unknown(walk, 32));
	}
}

static State* copy_state(const State* from) {
	State* state = alloc_zeroed(1, sizeof *state);
	*state = *from;
	state->def = alloc_zeroed((size_t)from->defs, sizeof *state->def);
	memcpy(state->def, from->def, (size_t)from->defs * sizeof *state->def);
	return state;
}

static void drop_state(State* state) {
	if (state) {
		free(state->def);
		free(state);
	}
}

static void merge_states(Walk* walk, State* state, const State* other) {
	for (int slot = 0; slot < VALUE_SLOTS; slot++) {
		if (state->value[slot] != other->value[slot]) {
			int left = walk->value[state->value[slot]].bits,
				right = walk->value[other->value[slot]].bits;
			state->value[slot] = vn_unknown(walk, left > right ? left : right);
			state->since[slot] = ++walk->clock;
		} else if (state->since[slot] < other->since[slot]) {
			state->since[slot] = other->since[slot];
		}
	}
	if (state->word_state != other->word_state ||
		state->bounded_word != other->bounded_word ||
		state->low != other->low || state->high != other->high) {
		state->word_state = WORD_WITHOUT_BOUNDS;
	}
	if (state->defs > other->defs) {
		state->defs = other->defs;
	}
	for (int id = 0; id < state->defs; id++) {
		if (state->def[id] != other->def[id]) {
			state->def[id] = 0;
		}
	}
}

static void save_state_for_label(Walk* walk, const IrArg* label) {
	if (walk->reach == REACHABLE) {
		walk->arrival[walk->arrivals++] =
			(Arrival){label->value, copy_state(walk->now)};
	}
}

static void merge_states_at_label(Walk* walk, const IrArg* label) {
	for (int k = 0; k < walk->arrivals; k++) {
		Arrival* arrival = &walk->arrival[k];
		if (!arrival->state || arrival->label != label->value) {
			continue;
		}
		if (walk->reach == REACHABLE) {
			merge_states(walk, walk->now, arrival->state);
			drop_state(arrival->state);
		} else {
			walk->now = arrival->state;
			walk->reach = REACHABLE;
		}
		arrival->state = NULL;
	}
}

static void drop_current_state(Walk* walk) {
	if (walk->reach == REACHABLE) {
		drop_state(walk->now);
		walk->reach = UNREACHABLE;
	}
}

static int vn_find_def(const Walk* walk, int id) {
	return id < walk->now->defs ? walk->now->def[id] - 1 : NONE;
}

static void vn_note_def(Walk* walk, int id, int at) {
	State* now = walk->now;
	if (id >= now->defs) {
		int* grown = alloc_zeroed((size_t)walk->room, sizeof *grown);
		memcpy(grown, now->def, (size_t)now->defs * sizeof *grown);
		free(now->def);
		now->def = grown;
		now->defs = walk->room;
	}
	now->def[id] = at + 1;
}

static bool replace_if_different(Walk* walk, int at, IrOp op) {
	const IrOp* old = &walk->block->op[at];
	bool same = old->code == op.code && old->n == op.n;
	for (int k = 0; same && k < op.n; k++) {
		same = same_arg(&old->args[k], &op.args[k]);
	}
	if (same || !op_replace(walk->ir, walk->block, at, op)) {
		return false;
	}
	walk->matches++;
	return true;
}

static void forward_operands(Walk* walk, int at) {
	IrOp op = walk->block->op[at];
	uint64_t constant = 0;
	for (int k = 0; k < op.n; k++) {
		if (!(ir_forms[op.code].reads >> k & 1) ||
			!is_temp_or_reg(&op.args[k])) {
			continue;
		}
		int id = walk->now->value[slot_of(&op.args[k])];
		if (vn_is_const(walk, id, &constant)) {
			op.args[k] = ARG_CONST(constant);
			continue;
		}
		int def = vn_find_def(walk, id);
		op.args[k] = slot_arg(vn_holder(walk, id));
		if (def >= 0 && is_temp(&op.args[k]) &&
			is_temp(op_dest(&walk->block->op[def])) &&
			!op_dest_is(&walk->block->op[def], &op.args[k])) {
			walk->def_state[def] = DEF_WANTED;
		}
	}
	replace_if_different(walk, at, op);
}

static bool adds_constant(const IrOp* op) {
	uint64_t constant = 0;
	return (op_is(op, IR_OP_ADD) || op_is(op, IR_OP_SUB)) &&
		   is_const(op_src2(op), &constant);
}

static bool rewrite_as_add_to_slot(Walk* walk, int at, int from, int id) {
	uint32_t old = 0, new = 0;
	IrArg dest = *op_dest(&walk->block->op[at]);
	if (vn_split_offset(walk, walk->now->value[from], &old) !=
		vn_split_offset(walk, id, &new)) {
		return false;
	}
	replace_if_different(
		walk, at,
		OP(IR_OP_ADD, ARG_NUM(32), dest, slot_arg(from), ARG_CONST(new - old)));
	return true;
}

static bool rewrite_as_add_to_neighbour(Walk* walk, int at, int id) {
	uint32_t offset = 0;
	int base = vn_split_offset(walk, id, &offset), best = NONE;
	for (int slot = 0; slot < SLOTS; slot++) {
		if (vn_split_offset(walk, walk->now->value[slot], &offset) == base &&
			(best < 0 || walk->now->since[slot] < walk->now->since[best])) {
			best = slot;
		}
	}
	if (best >= 0) {
		return rewrite_as_add_to_slot(walk, at, best, id);
	}
	for (int near = 0; near < walk->now->defs && near < walk->values; near++) {
		if (vn_find_def(walk, near) >= 0 && vn_find_def(walk, near) < at &&
			vn_split_offset(walk, near, &offset) == base) {
			walk->def_state[vn_find_def(walk, near)] = DEF_WANTED;
			return false;
		}
	}
	return false;
}

static bool forward_result(Walk* walk, int at) {
	const IrOp* op = &walk->block->op[at];
	IrArg dest = *op_dest(op);
	uint64_t constant = 0;
	int id = vn_of_op(walk, op), slot = slot_of(&dest);
	if (walk->now->value[slot] == id) {
		op_remove(walk->block, at);
		walk->matches++;
		return true;
	}
	if (!is_wide(op)) {
		int from = vn_holder(walk, id), def = vn_find_def(walk, id);
		if (vn_is_const(walk, id, &constant)) {
			replace_if_different(
				walk, at,
				OP(IR_OP_MOV, ARG_NUM(32), dest, ARG_CONST(constant)));
		} else if (is_reg(&dest) &&
				   rewrite_as_add_to_slot(walk, at, slot, id)) {
			if (def < 0) {
				vn_note_def(walk, id, at);
			}
		} else if (from >= 0) {
			replace_if_different(
				walk, at, OP(IR_OP_MOV, ARG_NUM(32), dest, slot_arg(from)));
		} else {
			if (def >= 0) {
				walk->def_state[def] = DEF_WANTED;
			} else {
				vn_note_def(walk, id, at);
			}
			if (!vn_is_sum(walk, id) || adds_constant(op) ||
				!rewrite_as_add_to_neighbour(walk, at, id)) {
				forward_operands(walk, at);
			}
		}
	}
	vn_set_slot(walk, slot, id);
	return false;
}

static void vn_note_word_bound(Walk* walk, const IrOp* op) {
	uint64_t most = 0;
	uint32_t offset = 0;
	if (is_wide(op) || walk->now->word_state == WORD_WITH_BOUNDS ||
		!arg_is(op_cond(op), ARG_COND(IR_GTU)) ||
		!is_const(op_src2(op), &most) || most > 0xffff ||
		!is_temp_or_reg(op_src(op))) {
		return;
	}
	int base = vn_split_offset(walk, vn_of_arg(walk, op_src(op)), &offset);
	const Value* word = &walk->value[base];
	int64_t by = (int32_t)offset;
	if (word->kind != VN_BITS || word->part[1] || word->part[2] != 16 ||
		by < -0xffff || by > 0xffff) {
		return;
	}
	walk->now->word_state = WORD_WITH_BOUNDS;
	walk->now->bounded_word = base;
	walk->now->low = by < 0 ? -by : 0;
	walk->now->high = (int64_t)most - by;
}

static bool forward_op(Walk* walk, int at) {
	const IrOp* op = &walk->block->op[at];
	int loaded = 0;
	if (op_is(op, IR_OP_LABEL)) {
		merge_states_at_label(walk, op_label(op));
		return false;
	}
	if (walk->reach == UNREACHABLE) {
		return false;
	}
	if (op_only_computes_dest(op)) {
		return forward_result(walk, at);
	}
	switch (op->code) {
		case IR_OP_INSN:
		case IR_OP_COVERS:
		case IR_OP_COUNT:
			break;
		case IR_OP_BR:
			save_state_for_label(walk, op_target(op));
			drop_current_state(walk);
			break;
		case IR_OP_BRCOND:
			if (!is_wide(op)) {
				forward_operands(walk, at);
			}
			op = &walk->block->op[at];
			save_state_for_label(walk, op_target(op));
			vn_note_word_bound(walk, op);
			break;
		case IR_OP_JUMP:
		case IR_OP_LEAVE:
			drop_current_state(walk);
			break;
		case IR_OP_SETENV:
			forward_operands(walk, at);
			op = &walk->block->op[at];
			vn_set_slot(walk, SLOT_FIELDS + (int)op_field(op)->value,
						vn_of_arg(walk, op_src(op)));
			break;
		case IR_OP_LOAD:
			if (!is_wide(op)) {
				forward_operands(walk, at);
			}
			op = &walk->block->op[at];
			loaded =
				vn_unknown(walk, op_size_arg(op)->value & 1 ? op_width(op)
															: 8 * op_bytes(op));
			vn_set_slot(walk, slot_of(op_dest(op)), loaded);
			if (!is_wide(op)) {
				vn_note_def(walk, loaded, at);
			}
			break;
		case IR_OP_STORE:
			if (!is_wide(op)) {
				forward_operands(walk, at);
			}
			break;
		default:
			vn_forget_registers_and_fields(walk, op_hidden_writes(op));
			if (op_dest(op)) {
				vn_set_slot(walk, slot_of(op_dest(op)), vn_unknown(walk, 64));
			}
			break;
	}
	return false;
}

static void keep_wanted(Walk* walk) {
	for (int at = walk->block->nop - 1; at >= 0; at--) {
		IrOp op = walk->block->op[at];
		if (walk->def_state[at] == DEF_NOT_WANTED) {
			continue;
		}
		int temp = first_free_temp(walk->block, 1);
		if (temp < 0) {
			break;
		}
		IrArg dest = *op_dest(&op), kept_in = ARG_TEMP(temp, 0);
		if (replace_dest(walk->ir, walk->block, at, &kept_in) &&
			op_insert(walk->ir, walk->block, at + 1,
					  OP(IR_OP_MOV, ARG_NUM(32), dest, kept_in))) {
			walk->matches++;
		}
	}
}

static bool forward_once(Ir* ir, IrBlock* block, int* matches) {
	Walk walk = {
		.ir = ir,
		.block = block,
		.value = alloc_zeroed(1024, sizeof(Value)),
		.bucket = alloc_zeroed(4096, sizeof(int)),
		.room = 1024,
		.buckets = 4096,
		.arrival = alloc_zeroed((size_t)block->nop, sizeof(Arrival)),
		.reach = REACHABLE,
		.now = alloc_zeroed(1, sizeof(State)),
		.def_state = alloc_zeroed((size_t)block->nop, sizeof(DefState))};
	walk.now->def = alloc_zeroed(1, sizeof(int));
	vn_forget_registers_and_fields(&walk, (1U << IR_REGS) - 1);
	for (int slot = SLOT_TEMPS; slot < SLOTS; slot++) {
		vn_set_slot(&walk, slot, vn_unknown(&walk, 64));
	}
	for (int at = 0; at < block->nop; at++) {
		if (forward_op(&walk, at)) {
			at--;
		}
	}
	keep_wanted(&walk);
	drop_current_state(&walk);
	for (int k = 0; k < walk.arrivals; k++) {
		drop_state(walk.arrival[k].state);
	}
	free(walk.value);
	free(walk.bucket);
	free(walk.arrival);
	free(walk.def_state);
	*matches += (int)walk.matches;
	return walk.matches != 0;
}

static int rewrite(Ir* ir, IrBlock* block) {
	int matches = 0;
	if (!only_branches_forward(block)) {
		return 0;
	}
	while (forward_once(ir, block, &matches)) {
	}
	return matches;
}

PASS_CHANGE_BLOCKS(idiom_forward_values, "idiom-forward-values", "IDIOM-10",
				   rewrite);
