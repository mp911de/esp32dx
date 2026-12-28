#include "place.h"

#include "pass.h"

static bool ends_trace(const IrOp* op) {
	return op_is(op, IR_OP_JUMP) || op_is(op, IR_OP_LABEL) ||
		   !op_names_its_writes(op);
}

static void add_term(Place* p, const IrArg* value, int def) {
	if (p->n < PLACE_TERMS) {
		p->term[p->n].value = value;
		p->term[p->n].def = def;
	}
	if (p->n < PLACE_OVERFLOW) {
		p->n++;
	}
}

static void add_place(Place* first, const Place* second) {
	first->off += second->off;
	for (int i = 0; i < second->n; i++) {
		add_term(first, i < PLACE_TERMS ? second->term[i].value : NULL,
				 i < PLACE_TERMS ? second->term[i].def : -1);
	}
}

void place_trace(const IrBlock* block, const IrArg* value, int at, Place* p) {
	uint64_t constant = 0;
	if (is_const(value, &constant)) {
		p->off += (uint32_t)constant;
		return;
	}
	while (at-- > 0) {
		const IrOp* op = &block->op[at];
		if (same_arg(op_dest(op), value)) {
			if (op_width(op) == 32 &&
				(op_is(op, IR_OP_MOV) || op_is(op, IR_OP_ZEXT16))) {
				place_trace(block, op_src(op), at, p);
				return;
			}
			if (op_width(op) == 32 && op_is(op, IR_OP_ADD) &&
				same_arg(op_src(op), op_src2(op))) {
				Place half = {0};
				place_trace(block, op_src(op), at, &half);
				add_place(p, &half);
				add_place(p, &half);
				return;
			}
			if (op_width(op) == 32 && op_is(op, IR_OP_ADD)) {
				place_trace(block, op_src(op), at, p);
				place_trace(block, op_src2(op), at, p);
				return;
			}
			break;
		}
		if (ends_trace(op)) {
			break;
		}
	}
	add_term(p, value, at);
}

Place place(const IrBlock* block, int at) {
	Place p = {.bytes = op_bytes(&block->op[at])};
	place_trace(block, op_addr(&block->op[at]), at, &p);
	return p;
}

bool places_share_base(const Place* first, const Place* second) {
	if (first->n != second->n || first->n >= PLACE_OVERFLOW) {
		return false;
	}
	for (int i = 0; i < first->n; i++) {
		if (first->term[i].def != second->term[i].def ||
			!same_arg(first->term[i].value, second->term[i].value)) {
			return false;
		}
	}
	return true;
}

int place_span(const Place* first, const Place* second) {
	int32_t d = (int32_t)(second->off - first->off);
	if (d < -64 || d > 64) {
		return 65;
	}
	int lo = d < 0 ? d : 0, hi = d + second->bytes > first->bytes
									 ? d + second->bytes
									 : first->bytes;
	return hi - lo;
}

bool same_ops_within_64_bytes(const IrBlock* block, int i, int j) {
	if (block->op[i].code != block->op[j].code) {
		return false;
	}
	Place first = place(block, i), second = place(block, j);
	return places_share_base(&first, &second) &&
		   place_span(&first, &second) <= 64;
}

static bool is_segment_base(const IrArg* value) {
	return is_reg(value) && value->value >= IR_ES_BASE &&
		   value->value <= IR_GS_BASE;
}

Origin trace_segment_base_offset(const IrBlock* block, int at,
								 const IrArg* value) {
	static const IrArg none = {0}, zero = {.kind = IR_ARG_CONST};
	Origin p = {value, &none, 0, at};
	uint64_t constant = 0;
	while (is_temp(p.base)) {
		int k = find_writer_since_label(block, p.at, p.base);
		if (k < 0) {
			break;
		}
		const IrOp* op = &block->op[k];
		if (op_is(op, IR_OP_ADD) && is_const(op_src2(op), &constant)) {
			p.offset += (uint32_t)constant;
			p.base = op_src(op);
		} else if (op_is(op, IR_OP_ADD) && p.segment->kind == IR_ARG_NONE &&
				   is_segment_base(op_src2(op))) {
			p.segment = op_src2(op);
			p.base = op_src(op);
		} else if (op_is(op, IR_OP_ADD) && p.segment->kind == IR_ARG_NONE &&
				   is_segment_base(op_src(op))) {
			p.segment = op_src(op);
			p.base = op_src2(op);
		} else if (op_is(op, IR_OP_MOV) || op_is(op, IR_OP_ZEXT16)) {
			p.base = op_src(op);
		} else {
			break;
		}
		p.at = k;
	}
	if (is_const(p.base, &constant)) {
		p.offset += (uint32_t)constant;
		p.base = &zero;
	}
	return p;
}

bool places_adjacent(const Place* first, const Place* second) {
	int32_t d = (int32_t)(second->off - first->off);
	return d == first->bytes || -d == second->bytes;
}

bool places_overlap(const Place* first, const Place* second) {
	int32_t d = (int32_t)(second->off - first->off);
	return d < first->bytes && -d < second->bytes;
}

int find_adjacent_next_access(const IrBlock* block, int i, int* step) {
	const IrOp* access = &block->op[i];
	if (!op_accesses_memory(access)) {
		return -1;
	}
	int next = i + 1;
	while (next < block->nop && !op_accesses_memory(&block->op[next])) {
		next++;
	}
	if (next == block->nop || !straight_between(block, i, next) ||
		!op_is(&block->op[next], access->code) ||
		op_bytes(&block->op[next]) != op_bytes(access)) {
		return -1;
	}
	Origin p = trace_segment_base_offset(block, i, op_addr(access)),
		   q = trace_segment_base_offset(block, next,
										 op_addr(&block->op[next]));
	int32_t gap = (int32_t)(q.offset - p.offset);
	int from = p.at < q.at ? p.at : q.at, to = p.at < q.at ? q.at : p.at;
	if (!same_arg(p.base, q.base) || !same_arg(p.segment, q.segment) ||
		!unwritten_between(block, from - 1, to, p.base)) {
		return -1;
	}
	if (gap != op_bytes(access) && gap != -op_bytes(access)) {
		return -1;
	}
	*step = gap;
	return next;
}

bool is_pointer_step(const IrBlock* block, int at, const IrArg* reg) {
	const IrOp* op = &block->op[at];
	Place first = {0}, second = {0};
	if (!op_dest(op) || !same_arg(op_dest(op), reg)) {
		return false;
	}
	if (op_is(op, IR_OP_DEPOSIT) && same_arg(op_src(op), reg) &&
		(int)op_pos(op)->value == 0 && (int)op_len(op)->value == 16) {
		place_trace(block, op_src2(op), at, &first);
	} else if (op_is(op, IR_OP_ADD)) {
		place_trace(block, reg, at + 1, &first);
	} else {
		return false;
	}
	place_trace(block, reg, at, &second);
	return first.off != second.off && places_share_base(&first, &second);
}

bool already_paired(const IrBlock* block, int i) {
	bool odd = false;
	for (;;) {
		int prev = i - 1;
		while (prev >= 0 && !op_real(&block->op[prev])) {
			prev--;
		}
		if (prev < 0 || !op_accesses_memory(&block->op[prev]) ||
			!straight_between(block, prev, i) ||
			!same_ops_within_64_bytes(block, prev, i)) {
			return odd;
		}
		odd = !odd;
		i = prev;
	}
}

bool can_restart_before(const IrBlock* block, int i) {
	bool store = op_is(&block->op[i], IR_OP_STORE);
	if (!store && !is_temp(op_dest(&block->op[i]))) {
		return false;
	}
	while (--i >= 0) {
		const IrOp* op = &block->op[i];
		if (op_is(op, IR_OP_INSN)) {
			return true;
		}
		if (store ? !op_pure(op) : !op_pure(op) && !op_is(op, IR_OP_LOAD)) {
			return false;
		}
		if (!is_temp(op_dest(op))) {
			return false;
		}
	}
	return false;
}

int find_separated_pair_head(const IrBlock* block, int j) {
	if (!op_accesses_memory(&block->op[j]) || block->op[j].n != 4) {
		return -1;
	}
	int i = find_prev_impure(block, j);
	if (i < 0 || !op_accesses_memory(&block->op[i]) ||
		next_real(block, i) == j || !same_ops_within_64_bytes(block, i, j)) {
		return -1;
	}
	return can_restart_before(block, i) && !already_paired(block, i) ? i : -1;
}
