#include "pass.h"

enum { CODE_AT = 0, CODE_IP = 1, CODE_BYTES = 2, SHAPES = 32 };

typedef struct {
	uint32_t up, value;
	IrOp mark;
	bool load;
} Move;

static bool ops_are(const IrOp* op, const IrOp* want, int count) {
	for (int i = 0; i < count; i++) {
		if (op[i].code != want[i].code || op[i].n != want[i].n) {
			return false;
		}
		for (int k = 0; k < op[i].n; k++) {
			if (!same_arg(&op[i].args[k], &want[i].args[k])) {
				return false;
			}
		}
	}
	return true;
}

static int read_test(const IrOp* op, int left, Move* move, uint64_t* other) {
	const IrArg bytes = ARG_TEMP(CODE_BYTES, 0);
	const int shifts = left > 1 && op_is(&op[1], IR_OP_SHL);
	const int count = 2 + shifts;
	if (left <= count || !op_is(&op[count - 1], IR_OP_BRCOND) ||
		op[count - 1].args[3].kind != IR_ARG_CONST) {
		return 0;
	}
	const IrArg* branch = op[count - 1].args;
	IrOp want[3] = {OP(IR_OP_PEEK, ARG_NUM(32), bytes, ARG_TEMP(CODE_AT, 0),
					   ARG_HEX(0), ARG_LOAD(IR_32U)),
					OP(IR_OP_SHL, ARG_NUM(32), bytes, bytes, op[1].args[3])};
	want[count - 1] = OP(IR_OP_BRCOND, ARG_NUM(32), ARG_COND(IR_NE), bytes,
						 branch[3], branch[4]);
	move->up = shifts ? (uint32_t)op[1].args[3].value : 0;
	move->value = (uint32_t)branch[3].value;
	*other = branch[4].value;
	return move->up < 32 && ops_are(op, want, count) ? count : 0;
}

static bool in_range(const IrArg* arg, uint64_t first, uint64_t last) {
	return is_reg(arg) && arg->value >= first && arg->value <= last;
}

static bool read_move(const IrOp* op, int left, Move* move) {
	enum { COUNT, INSN, HOLE, SUM, LOW, AT, ACCESS, PART };
	move->load = left > ACCESS && op_is(&op[ACCESS], IR_OP_LOAD);
	const int past = PART + move->load, count = past + 4;
	if (left < count) {
		return false;
	}
	const IrArg at = ARG_TEMP(CODE_AT, 0), ip = ARG_TEMP(CODE_IP, 0);
	const IrArg hole = op[HOLE].args[1], from = op[HOLE].args[3];
	const IrArg read = op[HOLE].args[4], index = op[SUM].args[2];
	const IrArg address = op[SUM].args[1], base = op[AT].args[3];
	const IrArg loaded = op[ACCESS].args[1], bytes = op[past].args[3];
	const IrArg value = move->load ? op[PART].args[1] : loaded;
	if (!is_temp(&hole) || !is_temp(&address) ||
		!in_range(&index, IR_EAX, IR_EDI) ||
		!in_range(&base, IR_ES_BASE, IR_GS_BASE) ||
		!in_range(&value, IR_EAX, IR_EBX) ||
		(move->load && !is_temp(&loaded)) ||
		(read.value != IR_8S && read.value != IR_16S) ||
		bytes.kind != IR_ARG_CONST || !bytes.value || bytes.value > 8 ||
		same_arg(&index, &value)) {
		return false;
	}
	const IrArg width = ARG_NUM(32);
	const IrOp want[] = {
		OP(IR_OP_COUNT, ARG_NUM(1)),
		OP(IR_OP_INSN, op[INSN].args[0], ARG_NUM(0)),
		OP(IR_OP_PEEK, width, hole, at, from, read),
		OP(IR_OP_ADD, width, address, index, hole),
		OP(IR_OP_ZEXT16, width, address, address),
		OP(IR_OP_ADD, width, address, address, base),
		move->load ? OP(IR_OP_LOAD, width, loaded, address, ARG_LOAD(IR_8U))
				   : OP(IR_OP_STORE, width, value, address, ARG_NUM(8)),
	};
	const IrOp part =
		OP(IR_OP_DEPOSIT, width, value, value, loaded, ARG_NUM(0), ARG_NUM(8));
	const IrOp next[] = {
		OP(IR_OP_ADD, width, ip, ip, bytes),
		OP(IR_OP_MOV, width, ARG_REG(IR_EIP), ip),
		OP(IR_OP_ADD, width, at, at, bytes),
	};
	move->mark = OP(IR_OP_BUILT, ARG_NUM(move->load), ARG_NUM(bytes.value),
					ARG_NUM(move->up), ARG_HEX(move->value), from, read, value,
					index, base);
	return ops_are(op, want, PART) &&
		   (!move->load || ops_are(&op[PART], &part, 1)) &&
		   ops_are(&op[past], next, 3) && op_is(&op[past + 3], IR_OP_BR);
}

static bool apart(const Move* first, const Move* second) {
	const uint32_t up = first->up > second->up ? first->up : second->up;
	return first->value << (up - first->up) != second->value
												   << (up - second->up);
}

static int find_op(const IrBlock* block, int at, IrOpcode code,
				   const uint64_t* label) {
	while (at < block->nop &&
		   !(op_is(&block->op[at], code) &&
			 (!label || block->op[at].args[0].value == *label))) {
		at++;
	}
	return at;
}

static int mark_moves(Ir* ir, IrBlock* block) {
	Move shape[SHAPES];
	const Move* found[2] = {NULL, NULL};
	if (block->key != IR_BUILT || ir_has_segments(ir->addressing) ||
		block_has_op(block, IR_OP_BUILT)) {
		return CHANGE_NONE;
	}
	int at = find_op(block, 0, IR_OP_PEEK, NULL);
	for (int n = 0; at < block->nop && n < SHAPES && !(found[0] && found[1]);
		 n++) {
		Move* move = &shape[n];
		uint64_t other = 0;
		const int test =
			read_test(&block->op[at], block->nop - at, move, &other);
		if (!test) {
			return CHANGE_NONE;
		}
		bool first =
			read_move(&block->op[at + test], block->nop - at - test, move) &&
			!found[move->load];
		for (int i = 0; i < n; i++) {
			first &= apart(&shape[i], move);
		}
		if (first) {
			found[move->load] = move;
		}
		at = find_op(block, at, IR_OP_LABEL, &other) + 1;
		if (!other || at >= block->nop || !op_is(&block->op[at], IR_OP_PEEK)) {
			break;
		}
	}
	const Move *store = found[0], *load = found[1];
	if (!store) {
		return CHANGE_NONE;
	}
	const bool both = load && same_arg(&load->mark.args[IR_BUILT_VALUE_REG],
									   &store->mark.args[IR_BUILT_VALUE_REG]);
	if ((both && !op_insert(ir, block, 0, load->mark)) ||
		!op_insert(ir, block, 0, store->mark)) {
		return CHANGE_FAILED;
	}
	return CHANGE_DONE;
}

PASS_CHANGE_BLOCKS(idiom_built_moves, "idiom-built-moves", "IDIOM-14",
				   mark_moves);
