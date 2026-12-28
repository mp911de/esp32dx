#include <string.h>

#include "../pass.h"

static bool is_esp_step(const IrOp* op, uint32_t* by) {
	uint64_t constant = 0;
	bool add = op_is(op, IR_OP_ADD);
	if ((!add && !op_is(op, IR_OP_SUB)) || op_width(op) != 32 ||
		!is_temp(op_dest(op))) {
		return false;
	}
	if (!arg_is(op_src(op), ARG_REG(IR_ESP)) ||
		!is_const(op_src2(op), &constant)) {
		return false;
	}
	*by = add ? (uint32_t)constant : -(uint32_t)constant;
	return true;
}

static int esp_write_width(const IrOp* op, const IrArg* value) {
	if (op_width(op) != 32 || !arg_is(op_dest(op), ARG_REG(IR_ESP))) {
		return 0;
	}
	if (op_is(op, IR_OP_MOV)) {
		return same_arg(op_src(op), value) ? 32 : 0;
	}
	if (!op_is(op, IR_OP_DEPOSIT) || !arg_is(op_src(op), ARG_REG(IR_ESP)) ||
		!same_arg(op_src2(op), value)) {
		return 0;
	}
	return arg_is(op_pos(op), ARG_NUM(0)) && arg_is(op_len(op), ARG_NUM(16))
			   ? 16
			   : 0;
}

static int find_next_esp_use(const IrBlock* block, int at) {
	while (++at < block->nop) {
		const IrOp* op = &block->op[at];
		const IrArg* dest = op_dest(op);
		if (op_reads(op, &ir_regs[IR_ESP]) ||
			(dest && arg_is(dest, ARG_REG(IR_ESP)))) {
			return at;
		}
		if (!op_pure(op) && !op_is(op, IR_OP_INSN) &&
			!op_is(op, IR_OP_FLAGS_ALL) && !op_is(op, IR_OP_FLAGS_C)) {
			return -1;
		}
	}
	return -1;
}

static int rewrite(Ir* ir, IrBlock* block, int j) {
	uint32_t first = 0, second = 0;
	if (!is_esp_step(&block->op[j], &first)) {
		return CHANGE_NONE;
	}
	int write = find_next_esp_use(block, j),
		width = write < 0 ? 0
						  : esp_write_width(&block->op[write],
											op_dest(&block->op[j]));
	if (!width || !is_only_use_on_straight_path(block, j, write)) {
		return CHANGE_NONE;
	}
	int next = find_next_esp_use(block, write);
	if (next < 0 || !is_esp_step(&block->op[next], &second)) {
		return CHANGE_NONE;
	}
	int last = find_next_esp_use(block, next);
	if (last < 0 ||
		esp_write_width(&block->op[last], op_dest(&block->op[next])) != width ||
		!is_only_use_on_straight_path(block, next, last)) {
		return CHANGE_NONE;
	}
	if (!straight_between(block, j, last)) {
		return CHANGE_NONE;
	}
	if (!op_replace(ir, block, next,
					OP(IR_OP_ADD, ARG_NUM(32), *op_dest(&block->op[next]),
					   ARG_REG(IR_ESP), ARG_CONST(first + second)))) {
		return CHANGE_FAILED;
	}
	op_remove(block, write);
	op_remove(block, j);
	return CHANGE_DONE;
}

PASS_CHANGE_OPS(fog_stack_delta, "fog-stack-delta", "FOG-21", rewrite,
				RESUME_START);
