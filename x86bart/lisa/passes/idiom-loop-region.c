#include <stdlib.h>
#include <string.h>

#include "../pass.h"

enum { FAR = 1 << 20 };

typedef struct {
	int block, depth, exit[2], exits, before, after, run, position;
	uint32_t back[LOOP_CALLS];
	bool explored, visited;
} Part;

typedef struct {
	const Ir* ir;
	Part part[LOOP_PARTS];
	int order[LOOP_PARTS], parts, placed;
} Region;

static const IrBlock* block_of(const Region* region, int part) {
	return &region->ir->block[region->part[part].block];
}

static bool is_exit(const IrOp* op) {
	return op_is(op, IR_OP_JUMP) || op_is(op, IR_OP_LEAVE);
}

static bool can_join_op(const IrBlock* block, int at) {
	const IrOp* op = &block->op[at];
	switch (op->code) {
		case IR_OP_LCALL16:
		case IR_OP_REP:
		case IR_OP_NATIVE_IRET:
		case IR_OP_NATIVE_INT:
		case IR_OP_NATIVE_POPF:
		case IR_OP_NATIVE_STI:
		case IR_OP_INTERP:
		case IR_OP_COUNT:
		case IR_OP_COVERS:
			return false;
		case IR_OP_SETENV:
			return !arg_is(op_field(op), ARG_FIELD(IR_SEL1)) &&
				   !arg_is(op_field(op), ARG_FIELD(IR_SEL2)) &&
				   !arg_is(op_field(op), ARG_FIELD(IR_EFLAGS));
		case IR_OP_LEAVE:
			return find_def_in_segment(block, at, &ir_regs[IR_EIP]) >= 0;
		default:
			return !op_reads(op, &ir_regs[IR_EIP]) &&
				   !op_writes(op, &ir_regs[IR_CS_BASE]);
	}
}

static bool can_join(const IrBlock* block) {
	if (block->kind != IR_CODE || block->next <= block->key ||
		block->next >> 16 != block->key >> 16) {
		return false;
	}
	for (int at = 0; at < block->nop; at++) {
		if (!can_join_op(block, at)) {
			return false;
		}
	}
	return true;
}

static bool pushes_return(const IrBlock* block) {
	for (int at = block->nop - 1; at >= 0; at--) {
		const IrOp* op = &block->op[at];
		if (op_is(op, IR_OP_STORE)) {
			return arg_is(op_store_value(op), ARG_CONST(block->next & 0xffff));
		}
		if (!op_real(op)) {
			return false;
		}
	}
	return false;
}

static int add_part(Region* region, int block, int depth,
					const uint32_t* back) {
	for (int i = 0; i < region->parts; i++) {
		const Part* part = &region->part[i];
		if (part->block == block && part->depth == depth &&
			!memcmp(part->back, back, (size_t)depth * sizeof *back)) {
			return i;
		}
	}
	if (region->parts == LOOP_PARTS) {
		return NONE;
	}
	Part* part = &region->part[region->parts];
	*part = (Part){.block = block,
				   .depth = depth,
				   .before = FAR,
				   .after = FAR,
				   .position = NONE};
	memcpy(part->back, back, (size_t)depth * sizeof *back);
	return region->parts++;
}

static int part_after_exit(Region* region, int from, const IrOp* op) {
	const IrBlock* block = block_of(region, from);
	uint32_t back[LOOP_CALLS], key = 0;
	int depth = region->part[from].depth;
	bool call = pushes_return(block);
	memcpy(back, region->part[from].back, sizeof back);
	if (op_is(op, IR_OP_LEAVE)) {
		if (call || !depth) {
			return NONE;
		}
		key = back[--depth];
	} else {
		const IrArg* target = op_target(op);
		if (region->ir->marked && target->kind != IR_ARG_MOVING_KEY) {
			return NONE;
		}
		key = (uint32_t)target->value;
		if (call && key != block->next) {
			if (depth == LOOP_CALLS) {
				return NONE;
			}
			back[depth++] = block->next;
		}
	}
	int to = find_block(region->ir, key);
	if (to < 0 || key >> 16 != block->key >> 16 ||
		!can_join(&region->ir->block[to])) {
		return NONE;
	}
	return add_part(region, to, depth, back);
}

static int nearest_unexplored(const Region* region) {
	int best = NONE, before = LOOP_ROUND_INSNS;
	for (int i = 0; i < region->parts; i++) {
		if (!region->part[i].explored && region->part[i].before < before) {
			best = i;
			before = region->part[i].before;
		}
	}
	return best;
}

static void explore(Region* region, int head) {
	static const uint32_t none[LOOP_CALLS];
	region->parts = region->placed = 0;
	add_part(region, head, 0, none);
	region->part[0].before = 0;
	for (int at = 0; at >= 0; at = nearest_unexplored(region)) {
		Part* part = &region->part[at];
		const IrBlock* block = block_of(region, at);
		int before = part->before + (int)block->icount;
		part->explored = true;
		for (int k = 0; k < block->nop && part->exits < 2; k++) {
			if (!is_exit(&block->op[k])) {
				continue;
			}
			int to = part_after_exit(region, at, &block->op[k]);
			part->exit[part->exits++] = to;
			if (to >= 0 && before < region->part[to].before) {
				region->part[to].before = before;
			}
		}
	}
}

static void measure_way_back(Region* region) {
	bool closer = true;
	while (closer) {
		closer = false;
		for (int i = 0; i < region->parts; i++) {
			Part* part = &region->part[i];
			for (int k = 0; k < part->exits; k++) {
				int to = part->exit[k];
				int after = to > 0 ? region->part[to].after : to < 0 ? FAR : 0;
				after += (int)block_of(region, i)->icount;
				if (after < part->after) {
					part->after = after;
					closer = true;
				}
			}
		}
	}
}

static bool is_inside(const Region* region, int part) {
	return part >= 0 && region->part[part].before + region->part[part].after <=
							LOOP_ROUND_INSNS;
}

static bool closes_loop(const Region* region) {
	for (int i = 0; i < region->parts; i++) {
		const Part* part = &region->part[i];
		if (part->depth || !is_inside(region, i) ||
			block_of(region, i)->key < block_of(region, 0)->key) {
			continue;
		}
		for (int k = 0; k < part->exits; k++) {
			if (!part->exit[k]) {
				return true;
			}
		}
	}
	return false;
}

static void visit(Region* region, int at) {
	Part* part = &region->part[at];
	int longest = 0;
	part->visited = true;
	for (int k = 0; k < part->exits; k++) {
		int to = part->exit[k];
		if (!is_inside(region, to)) {
			continue;
		}
		if (!region->part[to].visited) {
			visit(region, to);
		}
		if (region->part[to].run > longest) {
			longest = region->part[to].run;
		}
	}
	part->run = longest + (int)block_of(region, at)->icount;
	region->order[region->placed++] = at;
}

static void order_parts(Region* region) {
	visit(region, 0);
	for (int i = 0, j = region->placed - 1; i < j; i++, j--) {
		int swap = region->order[i];
		region->order[i] = region->order[j];
		region->order[j] = swap;
	}
	for (int i = 0; i < region->placed; i++) {
		region->part[region->order[i]].position = i;
	}
}

static bool put_ranges(Ir* ir, const Region* region, IrBlock* out) {
	bool good = true;
	for (int i = 0; i < ir->nblock; i++) {
		bool used = false;
		for (int k = 0; k < region->placed; k++) {
			used |= region->part[region->order[k]].block == i;
		}
		if (!used) {
			continue;
		}
		const IrBlock* block = &ir->block[i];
		IrArg* end = out->nop ? &out->op[out->nop - 1].args[1] : NULL;
		if (!end || block->key > end->value) {
			good &= op_append(ir, out,
							  OP(IR_OP_COVERS, program_key(ir, block->key),
								 program_key(ir, block->next)));
		} else if (block->next > end->value) {
			end->value = block->next;
		}
	}
	return good;
}

static int count_narrow_temps(const Region* region) {
	int count = 0;
	for (int i = 0; i < region->placed; i++) {
		const IrBlock* block = block_of(region, region->order[i]);
		for (int at = 0; at < block->nop; at++) {
			for (int k = 0; k < block->op[at].n; k++) {
				const IrArg* arg = &block->op[at].args[k];
				if (is_temp(arg) && !arg->wide && (int)arg->value >= count) {
					count = (int)arg->value + 1;
				}
			}
		}
	}
	return count;
}

static bool put_exit(Ir* ir, const Region* region, IrBlock* out, int from,
					 int to, bool last, IrOp op, int* labels) {
	const Part* target = to >= 0 ? &region->part[to] : NULL;
	bool later = target && target->position > region->part[from].position;
	if (!target || (to && !later) || (!to && op_is(&op, IR_OP_JUMP))) {
		return op_append(ir, out, op);
	}
	if (op_is(&op, IR_OP_JUMP)) {
		const IrOp* set = &out->op[out->nop - 1];
		if (op_pure(set) && op_writes(set, &ir_regs[IR_EIP])) {
			out->nop--;
		}
		return (last && target->position == region->part[from].position + 1) ||
			   op_append(ir, out, OP(IR_OP_BR, ARG_NUM(to)));
	}
	uint32_t key = block_of(region, to)->key;
	IrArg ip = ARG_CONST(key & 0xffff);
	if (to) {
		return op_append(ir, out,
						 OP(IR_OP_BRCOND, ARG_NUM(32), ARG_COND(IR_EQ),
							ARG_REG(IR_EIP), ip, ARG_NUM(to))) &&
			   op_append(ir, out, op);
	}
	int miss = (*labels)++;
	return op_append(ir, out,
					 OP(IR_OP_BRCOND, ARG_NUM(32), ARG_COND(IR_NE),
						ARG_REG(IR_EIP), ip, ARG_NUM(miss))) &&
		   op_append(ir, out, OP(IR_OP_JUMP, program_key(ir, key))) &&
		   op_append(ir, out, OP(IR_OP_LABEL, ARG_NUM(miss))) &&
		   op_append(ir, out, op);
}

static bool put_part(Ir* ir, const Region* region, IrBlock* out, int at,
					 int narrow, int* labels) {
	const Part* part = &region->part[at];
	const IrBlock* block = block_of(region, at);
	int first = *labels, exits = 0;
	bool good = !at || op_append(ir, out, OP(IR_OP_LABEL, ARG_NUM(at)));
	good &= op_append(ir, out, OP(IR_OP_COUNT, ARG_NUM(block->icount)));
	*labels += first_free_label(block, 0);
	for (int i = 0; good && i < block->nop; i++) {
		IrOp op = block->op[i];
		for (int k = 0; k < op.n; k++) {
			char type = ir_forms[op.code].operands[k];
			if (is_temp(&op.args[k]) && op.args[k].wide) {
				op.args[k].value += (unsigned)narrow;
			} else if (type == 'l' || type == 'L') {
				op.args[k].value += (unsigned)first;
			}
		}
		if (is_exit(&op)) {
			int to = exits < part->exits ? part->exit[exits] : NONE;
			exits++;
			good = put_exit(ir, region, out, at, to, i == block->nop - 1, op,
							labels);
		} else {
			good = op_append(ir, out, op);
		}
	}
	return good;
}

static int join_loop(Ir* ir, IrBlock* head) {
	Region region = {.ir = ir};
	if (!can_join(head)) {
		return 0;
	}
	explore(&region, (int)(head - ir->block));
	measure_way_back(&region);
	if (!closes_loop(&region)) {
		return 0;
	}
	order_parts(&region);
	if (region.placed < 2 || region.part[0].run > LOOP_RUN_INSNS) {
		return 0;
	}
	IrBlock out = *head;
	out.op = NULL;
	out.nop = out.room = 0;
	out.icount = 0;
	int labels = LOOP_PARTS, narrow = count_narrow_temps(&region);
	bool good = put_ranges(ir, &region, &out);
	for (int i = 0; good && i < region.placed; i++) {
		good = put_part(ir, &region, &out, region.order[i], narrow, &labels);
	}
	if (!good || labels > IR_MAX_LABELS) {
		free(out.op);
		return 0;
	}
	free(head->op);
	*head = out;
	return 1;
}

static bool run(Ir* ir, unsigned* matches, char* error, size_t size) {
	unsigned before = 0;
	do {
		before = *matches;
		if (!change_blocks(ir, matches, error, size, join_loop)) {
			return false;
		}
	} while (*matches != before);
	return true;
}

const PassInfo pass_idiom_loop_region = {"idiom-loop-region", "IDIOM-09",
										 PASS_CHANGE, run};
