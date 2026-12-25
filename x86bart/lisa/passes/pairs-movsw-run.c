#include "../pass.h"

static bool is_movsw_body(const IrBlock* block, int from, int to) {
	const IrArg* value = NULL;
	bool copied = false, step = false, source = false, target = false;
	for (int i = from + 1; i < to; i++) {
		const IrOp* op = &block->op[i];
		const IrArg* dest = op_dest(op);
		if (op_is(op, IR_OP_LOAD) &&
			arg_is(op_size_arg(op), ARG_LOAD(IR_16U))) {
			value = op_dest(op);
		}
		copied |= op_is(op, IR_OP_STORE) &&
				  arg_is(op_size_arg(op), ARG_NUM(16)) &&
				  same_arg(op_store_value(op), value);
		step |=
			op_is(op, IR_OP_GETENV) && arg_is(op_field(op), ARG_FIELD(IR_DF));
		source |= dest && arg_is(dest, ARG_REG(IR_ESI));
		target |= dest && arg_is(dest, ARG_REG(IR_EDI));
	}
	return copied && step && source && target;
}

static unsigned match(const IrBlock* block) {
	unsigned count = 0;
	int run = 0;
	for (int j = next_insn_start(block, -1), next = 0; j < block->nop;
		 j = next) {
		next = next_insn_start(block, j);
		run = is_movsw_body(block, j, next) ? run + 1 : 0;
		if (run >= 3) {
			count++;
		}
	}
	return count;
}

PASS_COUNT_BLOCKS(pairs_movsw_run, "pairs-movsw-run", "PAIRS-03", match);
