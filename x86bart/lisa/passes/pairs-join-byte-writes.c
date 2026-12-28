#include "../pass.h"

static bool match_const_byte_deposit(const IrOp* op, const IrArg* reg, int* at,
									 uint32_t* byte) {
	uint64_t constant = 0;
	if (!op_is(op, IR_OP_DEPOSIT) || op_width(op) != 32 ||
		!is_reg(op_dest(op)) || !same_arg(op_dest(op), op_src(op))) {
		return false;
	}
	if ((reg && !same_arg(op_dest(op), reg)) ||
		!arg_is(op_len(op), ARG_NUM(8)) || !is_const(op_src2(op), &constant)) {
		return false;
	}
	if (!arg_is(op_pos(op), ARG_NUM(0)) && !arg_is(op_pos(op), ARG_NUM(8))) {
		return false;
	}
	*at = arg_is(op_pos(op), ARG_NUM(8)) ? 8 : 0;
	*byte = (uint32_t)(constant & 0xff) << *at;
	return true;
}

static int rewrite(Ir* ir, IrBlock* block) {
	int count = 0;
	for (int j = 0; j < block->nop; j++) {
		int first = 0, second = 0;
		uint32_t low = 0, high = 0;
		if (!match_const_byte_deposit(&block->op[j], NULL, &first, &low)) {
			continue;
		}
		const IrArg* reg = op_dest(&block->op[j]);
		int next = j + 1;
		while (next < block->nop && !op_reads(&block->op[next], reg)) {
			next++;
		}
		if (next == block->nop ||
			!match_const_byte_deposit(&block->op[next], reg, &second, &high) ||
			first == second || !unwritten_through_plain(block, j, next, reg)) {
			continue;
		}
		if (!op_replace(ir, block, next,
						OP(IR_OP_DEPOSIT, ARG_NUM(32), *reg, *reg,
						   ARG_CONST(low | high), ARG_NUM(0), ARG_NUM(16)))) {
			return CHANGE_FAILED;
		}
		op_remove(block, j--);
		count++;
	}
	return count;
}

PASS_CHANGE_BLOCKS(pairs_join_byte_writes, "pairs-join-byte-writes", "PAIRS-01",
				   rewrite);
