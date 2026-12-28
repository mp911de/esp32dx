#include <stdlib.h>

#include "../pass.h"

typedef struct {
	bool known[SLOTS];
	int by[SLOTS];
} Offsets;

typedef struct {
	int low, high, steps;
} Range;

static bool offset_of(const Offsets* now, const IrOp* op, int* by) {
	uint64_t constant = 0;
	const IrArg* from = op_is(op, IR_OP_DEPOSIT) ? op_src2(op) : op_src(op);
	if (op_width(op) != 32 || !from || !is_temp_or_reg(from) ||
		!now->known[slot_of(from)]) {
		return false;
	}
	*by = now->by[slot_of(from)];
	switch (op->code) {
		case IR_OP_MOV:
		case IR_OP_ZEXT16:
			return true;
		case IR_OP_DEPOSIT:
			return !op_pos(op)->value && op_len(op)->value == 16;
		case IR_OP_ADD:
		case IR_OP_SUB:
			if (!is_const(op_src2(op), &constant)) {
				return false;
			}
			*by +=
				op_is(op, IR_OP_ADD) ? (int16_t)constant : -(int16_t)constant;
			return *by > -0x8000 && *by < 0x8000;
		default:
			return false;
	}
}

static void merge_offsets(Offsets* at_label, bool* reached,
						  const Offsets* now) {
	for (int slot = 0; slot < SLOTS; slot++) {
		at_label->known[slot] =
			now->known[slot] &&
			(!*reached ||
			 (at_label->known[slot] && at_label->by[slot] == now->by[slot]));
		at_label->by[slot] = now->by[slot];
	}
	*reached = true;
}

static void track_op(const IrOp* op, Offsets* now, Range* range) {
	const IrArg* dest = op_dest(op);
	int by = 0;
	if (op_hidden_writes(op) >> IR_ESP & 1) {
		now->known[IR_ESP] = false;
	}
	if (!dest) {
		return;
	}
	bool known = op_pure(op) && offset_of(now, op, &by);
	now->known[slot_of(dest)] = known;
	now->by[slot_of(dest)] = by;
	if (known) {
		range->steps += arg_is(dest, ARG_REG(IR_ESP));
		range->low = by < range->low ? by : range->low;
		range->high = by > range->high ? by : range->high;
	}
}

typedef enum { UNREACHABLE, REACHABLE } Flow;

static Range stack_range(const IrBlock* block) {
	Range range = {0};
	Offsets now = {.known = {false}},
			*at_label = alloc_zeroed((size_t)block->nop, sizeof now);
	bool* reached = alloc_zeroed((size_t)block->nop, 1);
	Flow flow = REACHABLE;
	now.known[IR_ESP] = true;
	for (int at = 0; at < block->nop; at++) {
		const IrOp* op = &block->op[at];
		if (op_is(op, IR_OP_LABEL)) {
			if (flow == REACHABLE) {
				merge_offsets(&at_label[at], &reached[at], &now);
			}
			flow = reached[at] ? REACHABLE : UNREACHABLE;
			now = at_label[at];
		}
		if (flow == REACHABLE && op_is_branch(op)) {
			int label = find_label(block, op_target(op));
			merge_offsets(&at_label[label], &reached[label], &now);
		}
		if (op_ends_flow(op)) {
			flow = UNREACHABLE;
		}
		if (flow == REACHABLE) {
			track_op(op, &now, &range);
		}
	}
	free(at_label);
	free(reached);
	return range;
}

static int part_start(const IrBlock* block, int at) {
	while (at < block->nop && op_is(&block->op[at], IR_OP_LABEL)) {
		at++;
	}
	return at + 1 < block->nop && op_is(&block->op[at], IR_OP_COUNT) &&
				   op_is(&block->op[at + 1], IR_OP_INSN)
			   ? at
			   : NONE;
}

static bool find_first_part(const IrBlock* block, int* from, int* to) {
	int at = 0;
	while (at < block->nop && op_is(&block->op[at], IR_OP_COVERS)) {
		at++;
	}
	*from = at;
	if (block->icount || part_start(block, at) != at) {
		return false;
	}
	for (at++; at < block->nop; at++) {
		if (op_is(&block->op[at], IR_OP_LABEL) && part_start(block, at) > 0) {
			*to = at;
			return true;
		}
	}
	return false;
}

static bool put_jump(Ir* ir, const IrBlock* block, IrBlock* out, int label) {
	int part = label < 0 ? NONE : part_start(block, label);
	if (part < 0) {
		return false;
	}
	uint32_t ip = (uint32_t)op_insn_address(&block->op[part + 1])->value;
	uint32_t key = (block->key & 0xffff0000) | ip;
	return find_block(ir, key) >= 0 &&
		   op_append(
			   ir, out,
			   OP(IR_OP_MOV, ARG_NUM(32), ARG_REG(IR_EIP), ARG_CONST(ip))) &&
		   op_append(ir, out, OP(IR_OP_JUMP, program_key(ir, key)));
}

static bool put_first_part(Ir* ir, const IrBlock* block, IrBlock* out, int from,
						   int to, int label) {
	int away = block->nop;
	bool good = true;
	for (int at = from; good && at < to; at++) {
		IrOp op = block->op[at];
		const IrArg* number = op_label(&op) ? op_label(&op) : op_target(&op);
		int target = number && !op_is(&op, IR_OP_JUMP)
						 ? find_label(block, number)
						 : NONE;
		if (target >= to && op_is(&op, IR_OP_BR)) {
			good = put_jump(ir, block, out, target);
			continue;
		}
		if (target >= 0) {
			op.args[op.n - 1].value = (uint64_t)label + (uint64_t)target;
		}
		good = op_append(ir, out, op);
	}
	const IrOp* last = &block->op[to - 1];
	if (good && !op_ends_flow(last)) {
		good = put_jump(ir, block, out, to);
	}
	for (int at = to; good && at < away; at++) {
		bool used = false;
		for (int k = from; k < to; k++) {
			used |= op_is(&block->op[k], IR_OP_BRCOND) &&
					find_label(block, op_target(&block->op[k])) == at;
		}
		if (used) {
			good = op_append(ir, out, OP(IR_OP_LABEL, ARG_NUM(label + at))) &&
				   put_jump(ir, block, out, at);
		}
	}
	return good;
}

static int rewrite(Ir* ir, IrBlock* block) {
	int from = 0, to = 0, temp = first_free_temp(block, 1),
		label = first_free_label(block, block->nop + 1);
	if (temp < 0 || label < 0 || !block_jumps_to_itself(block) ||
		!only_branches_forward(block) || !find_first_part(block, &from, &to)) {
		return 0;
	}
	Range range = stack_range(block);
	if (range.steps < LOOP_STACK_STEPS) {
		return 0;
	}
	IrBlock out = *block;
	IrArg word = ARG_TEMP(temp, 0), slow = ARG_NUM(label + block->nop);
	out.op = NULL;
	out.nop = out.room = 0;
	bool good = true;
	for (int at = 0; good && at < block->nop; at++) {
		if (at == from) {
			good =
				op_append(
					ir, &out,
					OP(IR_OP_ZEXT16, ARG_NUM(32), word, ARG_REG(IR_ESP))) &&
				op_append(ir, &out,
						  OP(IR_OP_ADD, ARG_NUM(32), word, word,
							 ARG_CONST(range.low))) &&
				op_append(ir, &out,
						  OP(IR_OP_BRCOND, ARG_NUM(32), ARG_COND(IR_GTU), word,
							 ARG_CONST(0xffff - range.high + range.low), slow));
		}
		good = good && op_append(ir, &out, block->op[at]);
	}
	good = good && op_append(ir, &out, OP(IR_OP_LABEL, slow)) &&
		   put_first_part(ir, block, &out, from, to, label);
	if (!good) {
		free(out.op);
		return 0;
	}
	free(block->op);
	*block = out;
	return 1;
}

PASS_CHANGE_BLOCKS(idiom_stack_wrap_guard, "idiom-stack-wrap-guard", "IDIOM-13",
				   rewrite);
