#include "ir.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../cle/publish.h"

#define LIN(k) (((k) >> 16) * 16 + ((k) & 0xffff))

static const char* const kinds[] = {"code", "rep", "interp"};

const IrForm ir_forms[IR_OPS] = {
	{IR_OP_INSN, "insn", "xu", IR_ANNOTATION, -1, 0x0},
	{IR_OP_LABEL, "label", "L", IR_ANNOTATION | IR_CONTROL, -1, 0x0},
	{IR_OP_BR, "br", "l", IR_CONTROL | IR_NAMED_WRITES, -1, 0x0},
	{IR_OP_BRCOND, "brcond", "wcvvl", IR_CONTROL | IR_NAMED_WRITES | IR_SIZED,
	 -1, 0xc},
	{IR_OP_MOV, "mov", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_SETCOND, "setcond", "wcdvv", IR_PURE | IR_SIZED, 2, 0x18},
	{IR_OP_MOVCOND, "movcond", "wcdvvvv", IR_PURE | IR_SIZED, 2, 0x78},
	{IR_OP_ADD, "add", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_SUB, "sub", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_MUL, "mul", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_AND, "and", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_OR, "or", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_XOR, "xor", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_SHL, "shl", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_SHR, "shr", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_SAR, "sar", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_ROTL, "rotl", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_ROTR, "rotr", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_ANDC, "andc", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_ORC, "orc", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_EQV, "eqv", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_NOT, "not", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_NEG, "neg", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_SEXT8, "sext8", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_SEXT16, "sext16", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_ZEXT8, "zext8", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_ZEXT16, "zext16", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_SEXT32, "sext32", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_ZEXT32, "zext32", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_LO32, "lo32", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_HI32, "hi32", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_BSWAP32, "bswap32", "wdv", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_DEPOSIT, "deposit", "wdvvuu", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_EXTRACT, "extract", "wdvuu", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_SEXTRACT, "sextract", "wdvuu", IR_PURE | IR_SIZED, 1, 0x4},
	{IR_OP_EXTRACT2, "extract2", "wdvvu", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_CLZ, "clz", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_CTZ, "ctz", "wdvv", IR_PURE | IR_SIZED, 1, 0xc},
	{IR_OP_GETENV, "getenv", "dfz", IR_NAMED_WRITES, 0, 0x0},
	{IR_OP_SETENV, "setenv", "fv", IR_NAMED_WRITES, -1, 0x2},
	{IR_OP_LOAD, "load", "wdvm",
	 IR_MAY_FAULT | IR_NAMED_WRITES | IR_ACCESS | IR_SIZED, 1, 0x4},
	{IR_OP_STORE, "store", "wvvz",
	 IR_MAY_FAULT | IR_NAMED_WRITES | IR_ACCESS | IR_SIZED, -1, 0x6},
	{IR_OP_FLAGS_ALL, "flags_all", "dvvvv", IR_NAMED_WRITES | IR_FLAGS_CALC, 0,
	 0x1e},
	{IR_OP_FLAGS_C, "flags_c", "dvvvv", IR_NAMED_WRITES | IR_FLAGS_CALC, 0,
	 0x1e},
	{IR_OP_READ_EFLAGS, "read_eflags", "d", IR_NAMED_WRITES, 0, 0x0},
	{IR_OP_DIV, "div", "sv", IR_MAY_FAULT, -1, 0x2},
	{IR_OP_IDIV, "idiv", "sv", IR_MAY_FAULT, -1, 0x2},
	{IR_OP_AAM, "aam", "v", IR_MAY_FAULT, -1, 0x1},
	{IR_OP_AAD, "aad", "v", 0, -1, 0x1},
	{IR_OP_AAA, "aaa", "", 0, -1, 0x0},
	{IR_OP_AAS, "aas", "", 0, -1, 0x0},
	{IR_OP_DAA, "daa", "", 0, -1, 0x0},
	{IR_OP_DAS, "das", "", 0, -1, 0x0},
	{IR_OP_RCL, "rcl", "sdvv", 0, 1, 0xc},
	{IR_OP_RCR, "rcr", "sdvv", 0, 1, 0xc},
	{IR_OP_LCALL16, "lcall16", "vvv", IR_MAY_FAULT, -1, 0x7},
	{IR_OP_LEAVE, "leave", "", IR_MAY_FAULT, -1, 0x0},
	{IR_OP_JUMP, "jump", "k", IR_MAY_FAULT | IR_CONTROL | IR_NAMED_WRITES, -1,
	 0x0},
	{IR_OP_REP, "rep", "xngux", IR_MAY_FAULT, -1, 0x0},
	{IR_OP_NATIVE_IRET, "native_iret", "x", IR_MAY_FAULT, -1, 0x0},
	{IR_OP_NATIVE_INT, "native_int", "xxx", IR_MAY_FAULT, -1, 0x0},
	{IR_OP_NATIVE_POPF, "native_popf", "x", IR_MAY_FAULT, -1, 0x0},
	{IR_OP_NATIVE_STI, "native_sti", "x", IR_MAY_FAULT, -1, 0x0},
	{IR_OP_SYSTEM, "system", "xvvx", IR_MAY_FAULT, -1, 0x6},
	{IR_OP_PORT_READ, "port_read", "nvx", IR_MAY_FAULT, -1, 0x2},
	{IR_OP_PORT_WRITE, "port_write", "nvx", IR_MAY_FAULT, -1, 0x2},
	{IR_OP_INTERP, "interp", "x", IR_MAY_FAULT, -1, 0x0},
	{IR_OP_FETCH, "fetch", "wdxm", IR_MAY_FAULT | IR_NAMED_WRITES | IR_SIZED, 1,
	 0x0},
	{IR_OP_FETCH_TO, "fetch_to", "wdxm",
	 IR_MAY_FAULT | IR_NAMED_WRITES | IR_SIZED, 1, 0x0},
	{IR_OP_PLACE, "place", "wdv", IR_NAMED_WRITES | IR_SIZED, 1, 0x4},
	{IR_OP_PEEK, "peek", "wdvxm", IR_NAMED_WRITES | IR_SIZED, 1, 0x4},
	{IR_OP_COVERS, "covers", "KK", IR_ANNOTATION, -1, 0x0},
	{IR_OP_COUNT, "count", "u", IR_STEPS, -1, 0x0},
	{IR_OP_BUILT, "built", "uuuxxmvvv", IR_ANNOTATION, -1, 0x0},
};

static const char* const registers[IR_REGS] = {
	"eax",     "ecx",     "edx",     "ebx",     "esp",     "ebp",
	"esi",     "edi",     "eip",     "cc_dst",  "cc_src",  "cc_src2",
	"cc_op",   "es_base", "cs_base", "ss_base", "ds_base", "fs_base",
	"gs_base", "object0", "object1", "object2", "object3"};
static const char* const fields[IR_FIELDS] = {
	"sel0", "sel1", "sel2", "sel3", "sel4", "sel5", "eflags", "df", "ignored"};
static const char* const conditions[IR_CONDS] = {
	"never", "always", "eq",  "ne",  "lt",  "ge",
	"le",    "gt",     "ltu", "geu", "leu", "gtu"};
static const char* const loads[IR_LOADS] = {"8u",  "8s",  "16u",
											"16s", "32u", "32s"};
static const char* const letters[IR_LETTERS] = {"b", "w", "l"};
static const char* const segments[IR_SEGMENTS] = {"es", "cs", "ss",
												  "ds", "fs", "gs"};

static const struct {
	const char* const* names;
	int count;
} tables[] = {
	[IR_ARG_REG] = {registers, IR_REGS},
	[IR_ARG_COND] = {conditions, IR_CONDS},
	[IR_ARG_FIELD] = {fields, IR_FIELDS},
	[IR_ARG_LOAD] = {loads, IR_LOADS},
	[IR_ARG_LETTER] = {letters, IR_LETTERS},
	[IR_ARG_SEGMENT] = {segments, IR_SEGMENTS},
};

static bool fail(char* error, size_t size, const char* what,
				 const char* detail) {
	(void)snprintf(error, size, "%s%s%s", what, detail ? ": " : "",
				   detail ? detail : "");
	return false;
}

static bool parse_number(const char* s, size_t n, unsigned base, size_t max,
						 bool padded, uint64_t* value) {
	if (!n || n > max || (!padded && n > 1 && s[0] == '0')) {
		return false;
	}
	uint64_t v = 0;
	for (size_t i = 0; i < n; i++) {
		char c = s[i];
		unsigned d = 0;
		if (c >= '0' && c <= '9') {
			d = (unsigned)(c - '0');
		} else if (base == 16 && c >= 'a' && c <= 'f') {
			d = (unsigned)(c - 'a' + 10);
		} else {
			return false;
		}
		v = v * base + d;
	}
	*value = v;
	return true;
}

static bool parse_name(const char* s, uint32_t kind, IrArg* arg) {
	for (int i = 0; i < tables[kind].count; i++) {
		const char* name = tables[kind].names[i];
		if (*s == *name && !strcmp(s, name)) {
			*arg = (IrArg){.value = (uint64_t)i, .kind = kind};
			return true;
		}
	}
	return false;
}

static bool parse_value(const char* s, size_t n, IrArg* arg) {
	if (s[0] == '%') {
		return parse_name(s + 1, IR_ARG_REG, arg);
	}
	if (s[0] == 't' || s[0] == 'q') {
		*arg = (IrArg){.kind = IR_ARG_TEMP, .wide = s[0] == 'q'};
		return parse_number(s + 1, n - 1, 10, 9, false, &arg->value) &&
			   arg->value < IR_MAX_TEMPS;
	}
	if (s[0] != '$') {
		return false;
	}
	if (s[1] == '$') {
		*arg = (IrArg){.kind = IR_ARG_WIDE};
		return parse_number(s + 2, n - 2, 16, 16, false, &arg->value);
	}
	char mark = s[n - 1];
	*arg = (IrArg){.kind = mark == '!'   ? IR_ARG_SELECTOR
						   : mark == '^' ? IR_ARG_PARAGRAPH
										 : IR_ARG_CONST};
	return parse_number(s + 1, n - 1 - (arg->kind != IR_ARG_CONST), 16, 8,
						false, &arg->value);
}

static bool parse_arg(char type, const char* s, IrArg* arg) {
	size_t n = strlen(s);
	*arg = (IrArg){.kind = IR_ARG_NUMBER};
	switch (type) {
		case 'x':
			arg->kind = IR_ARG_HEX;
			return parse_number(s, n, 16, 8, false, &arg->value);
		case 'k':
		case 'K':
			arg->kind = n == 9 && s[8] == '!' ? IR_ARG_MOVING_KEY : IR_ARG_KEY;
			n -= arg->kind == IR_ARG_MOVING_KEY;
			return n == 8 && parse_number(s, n, 16, 8, true, &arg->value);
		case 'u':
		case 'L':
		case 'l':
		case 'w':
		case 'z':
		case 'n':
			return parse_number(s, n, 10, 9, false, &arg->value);
		case 'c':
			return parse_name(s, IR_ARG_COND, arg);
		case 'f':
			return parse_name(s, IR_ARG_FIELD, arg);
		case 'm':
			return parse_name(s, IR_ARG_LOAD, arg);
		case 's':
			return parse_name(s, IR_ARG_LETTER, arg);
		case 'g':
			return parse_name(s, IR_ARG_SEGMENT, arg);
		case 'd':
		case 'v':
			return n && parse_value(s, n, arg);
		default:
			return false;
	}
}

static char* put_text(char* at, const char* text) {
	size_t n = strlen(text);
	memcpy(at, text, n);
	return at + n;
}

static char* put_number(char* at, uint64_t v, unsigned base, int width) {
	char digit[24];
	int n = 0;
	do {
		digit[n++] = "0123456789abcdef"[v % base];
	} while (v /= base);
	while (n < width) {
		digit[n++] = '0';
	}
	while (n) {
		*at++ = digit[--n];
	}
	return at;
}

static char* put_arg(char* at, const IrArg* arg) {
	uint64_t v = arg->value;
	switch (arg->kind) {
		case IR_ARG_NUMBER:
			return put_number(at, v, 10, 1);
		case IR_ARG_HEX:
			return put_number(at, v, 16, 1);
		case IR_ARG_KEY:
			return put_number(at, v, 16, 8);
		case IR_ARG_MOVING_KEY:
			return put_text(put_number(at, v, 16, 8), "!");
		case IR_ARG_TEMP:
			return put_number(put_text(at, arg->wide ? "q" : "t"), v, 10, 1);
		case IR_ARG_CONST:
			return put_number(put_text(at, "$"), v, 16, 1);
		case IR_ARG_WIDE:
			return put_number(put_text(at, "$$"), v, 16, 1);
		case IR_ARG_SELECTOR:
			return put_text(put_number(put_text(at, "$"), v, 16, 1), "!");
		case IR_ARG_PARAGRAPH:
			return put_text(put_number(put_text(at, "$"), v, 16, 1), "^");
		case IR_ARG_RMW:
			return put_text(at, "rmw");
		case IR_ARG_REG:
		case IR_ARG_COND:
		case IR_ARG_FIELD:
		case IR_ARG_LOAD:
		case IR_ARG_LETTER:
		case IR_ARG_SEGMENT:
			if (v < (uint64_t)tables[arg->kind].count) {
				return put_text(
					put_text(at, arg->kind == IR_ARG_REG ? "%" : ""),
					tables[arg->kind].names[v]);
			}
			return put_text(at, "?");
		default:
			return put_text(at, "?");
	}
}

int ir_arg_text(const IrArg* arg, char* text, size_t size) {
	char whole[32];
	*put_arg(whole, arg) = 0;
	return snprintf(text, size, "%s", whole);
}

static bool among(uint64_t v, uint64_t first, uint64_t second, uint64_t third) {
	return v == first || v == second || v == third;
}

static bool named_ok(const IrArg* a, uint32_t kind) {
	return a->kind == kind && a->value < (uint64_t)tables[kind].count;
}

static bool destination_ok(const IrArg* a) {
	return named_ok(a, IR_ARG_REG) ||
		   (a->kind == IR_ARG_TEMP && a->value < IR_MAX_TEMPS);
}

static bool value_ok(const IrArg* a, IrAddressing addressing,
					 const bool* defined) {
	switch (a->kind) {
		case IR_ARG_CONST:
			return a->value <= 0xffffffff;
		case IR_ARG_WIDE:
			return true;
		case IR_ARG_SELECTOR:
			return addressing == IR_MARKED && a->value <= 0xffff;
		case IR_ARG_PARAGRAPH:
			return addressing == IR_MARKED && a->value <= 0xffff0 &&
				   !(a->value & 15);
		case IR_ARG_TEMP:
			return destination_ok(a) && (!defined || defined[a->value]);
		default:
			return destination_ok(a);
	}
}

static bool arg_ok(char type, const IrArg* a, IrAddressing addressing,
				   const bool* defined, const bool* labels) {
	bool number = a->kind == IR_ARG_NUMBER;
	switch (type) {
		case 'x':
			return a->kind == IR_ARG_HEX && a->value <= 0xffffffff;
		case 'k':
			return (a->kind == IR_ARG_KEY || (addressing == IR_MARKED &&
											  a->kind == IR_ARG_MOVING_KEY)) &&
				   a->value <= 0xffffffff;
		case 'K':
			return a->kind == (addressing == IR_MARKED ? IR_ARG_MOVING_KEY
													   : IR_ARG_KEY) &&
				   a->value <= 0xffffffff;
		case 'u':
		case 'L':
			return number && a->value <= 999999999;
		case 'l':
			return number && a->value < IR_MAX_LABELS &&
				   (!labels || labels[a->value]);
		case 'w':
			return number && (a->value == 32 || a->value == 64);
		case 'z':
			return number && among(a->value, 8, 16, 32);
		case 'n':
			return number && among(a->value, 1, 2, 4);
		case 'c':
			return named_ok(a, IR_ARG_COND);
		case 'f':
			return named_ok(a, IR_ARG_FIELD);
		case 'm':
			return named_ok(a, IR_ARG_LOAD);
		case 's':
			return named_ok(a, IR_ARG_LETTER);
		case 'g':
			return named_ok(a, IR_ARG_SEGMENT);
		case 'd':
			return destination_ok(a);
		case 'v':
			return value_ok(a, addressing, defined);
		default:
			return false;
	}
}

static bool bit_field_ok(const IrOp* op) {
	bool two = op->code == IR_OP_EXTRACT2;
	if (!two && op->code != IR_OP_DEPOSIT && op->code != IR_OP_EXTRACT &&
		op->code != IR_OP_SEXTRACT) {
		return true;
	}
	uint64_t width = op->args[0].value;
	if (two) {
		return width == 32 && op->args[op->n - 1].value <= width;
	}
	uint64_t pos = op->args[op->n - 2].value, len = op->args[op->n - 1].value;
	return len >= 1 && len <= width && pos <= width - len;
}

static bool register_ok(const IrArg* a, uint64_t first, uint64_t last) {
	return a->kind == IR_ARG_REG && a->value >= first && a->value <= last;
}

static bool built_ok(const IrOp* op) {
	const IrArg* a = op->args;
	return op->code != IR_OP_BUILT ||
		   (a[IR_BUILT_LOAD].value <= 1 && a[IR_BUILT_BYTES].value >= 1 &&
			a[IR_BUILT_BYTES].value <= 8 && a[IR_BUILT_UP].value < 32 &&
			(a[IR_BUILT_READ].value == IR_8S ||
			 a[IR_BUILT_READ].value == IR_16S) &&
			register_ok(&a[IR_BUILT_VALUE_REG], IR_EAX, IR_EBX) &&
			register_ok(&a[IR_BUILT_INDEX_REG], IR_EAX, IR_EDI) &&
			register_ok(&a[IR_BUILT_BASE_REG], IR_ES_BASE, IR_GS_BASE) &&
			a[IR_BUILT_INDEX_REG].value != a[IR_BUILT_VALUE_REG].value);
}

static int operand_count(const IrOp* op) {
	int have = op->n;
	if (op->code == IR_OP_LOAD && have == 5 && op->args[4].kind == IR_ARG_RMW) {
		have--;
	}
	return have;
}

static const IrForm* check_op(const IrOp* op, IrAddressing addressing,
							  const bool* defined, const bool* labels,
							  char* error, size_t size) {
	if ((unsigned)op->code >= IR_OPS) {
		(void)fail(error, size, "unknown op", NULL);
		return NULL;
	}
	const IrForm* f = &ir_forms[op->code];
	int want = (int)strlen(f->operands);
	if (op->n < 0 || op->n > IR_MAX_ARGS || operand_count(op) != want) {
		(void)fail(error, size, "wrong operand count", f->name);
		return NULL;
	}
	for (int j = 0; j < want; j++) {
		if (!arg_ok(f->operands[j], &op->args[j], addressing, defined,
					labels)) {
			char text[32];
			(void)ir_arg_text(&op->args[j], text, sizeof text);
			(void)snprintf(error, size, "bad operand of %s: %s", f->name, text);
			return NULL;
		}
	}
	if (!bit_field_ok(op)) {
		(void)fail(error, size, "bad bit field", f->name);
		return NULL;
	}
	if (!built_ok(op)) {
		(void)fail(error, size, "bad move", f->name);
		return NULL;
	}
	return f;
}

bool ir_check_op(const IrOp* op, IrAddressing addressing, char* error,
				 size_t size) {
	return check_op(op, addressing, NULL, NULL, error, size) != NULL;
}

static bool label_ok(const IrOp* op) {
	return op->n == 1 && op->args[0].kind == IR_ARG_NUMBER &&
		   op->args[0].value < IR_MAX_LABELS;
}

static bool check_block(const IrBlock* block, IrAddressing addressing,
						bool* labels, char* error, size_t size) {
	bool defined[IR_MAX_TEMPS] = {false};
	for (int i = 0; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		if (op->code != IR_OP_LABEL) {
			continue;
		}
		if (!label_ok(op) || labels[op->args[0].value]) {
			char text[32];
			if (op->n > 0) {
				(void)ir_arg_text(&op->args[0], text, sizeof text);
			}
			return fail(error, size, "bad or repeated label",
						op->n > 0 ? text : NULL);
		}
		labels[op->args[0].value] = true;
	}
	for (int i = 0; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		const IrForm* f =
			check_op(op, addressing, defined, labels, error, size);
		if (!f) {
			return false;
		}
		for (int j = 0; f->operands[j]; j++) {
			if (f->operands[j] == 'd' && op->args[j].kind == IR_ARG_TEMP) {
				defined[op->args[j].value] = true;
			}
		}
	}
	return true;
}

static bool validate_block(const IrBlock* block, IrAddressing addressing,
						   char* error, size_t size) {
	static bool labels[IR_MAX_LABELS];
	bool good = check_block(block, addressing, labels, error, size);
	for (int i = 0; i < block->nop; i++) {
		if (block->op[i].code == IR_OP_LABEL && label_ok(&block->op[i])) {
			labels[block->op[i].args[0].value] = false;
		}
	}
	return good;
}

static bool covers_ok(const Ir* ir, const IrBlock* block) {
	for (int i = 0; i < block->nop; i++) {
		const IrOp* op = &block->op[i];
		uint32_t key = (uint32_t)op->args[0].value;
		uint32_t next = (uint32_t)op->args[1].value;
		if (op->code == IR_OP_COVERS &&
			((ir_has_segments(ir->addressing) && ir->addressing != IR_FLAT32) ||
			 ir_segment(ir, key) != ir_segment(ir, next) || key >= next ||
			 (ir->addressing != IR_FLAT32 &&
			  (LIN(key) < ir->lo || LIN(next) > ir->hi)))) {
			return false;
		}
	}
	return true;
}

bool ir_validate(const Ir* ir, char* error, size_t size) {
	bool segmented = ir_has_segments(ir->addressing);
	if (ir->lo >= ir->hi) {
		return fail(error, size, "empty range", NULL);
	}
	for (int i = 0; i < ir->nblock; i++) {
		const IrBlock* block = &ir->block[i];
		char where[96], detail[160];
		(void)snprintf(where, sizeof where, "block %08" PRIx32, block->key);
		if (i && ir->block[i - 1].key >= block->key) {
			return fail(error, size, where, "out of order or repeated");
		}
		uint32_t segment = ir_segment(ir, block->key);
		uint32_t at = segmented ? ir_offset(ir, block->key) : LIN(block->key);
		if (segmented && (!segment || segment > ir->segments)) {
			return fail(error, size, where, "outside the segments");
		}
		if ((at < ir->lo || at >= ir->hi) &&
			(ir->segments || block->key != IR_BUILT)) {
			return fail(error, size, where, "outside the range");
		}
		if (!validate_block(block, ir->addressing, detail, sizeof detail)) {
			return fail(error, size, where, detail);
		}
		if (!covers_ok(ir, block)) {
			return fail(error, size, where, "bad covered range");
		}
	}
	return true;
}

static char* read_text(const char* path, char* error, size_t size) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		fail(error, size, "cannot read", strerror(errno));
		return NULL;
	}
	char* text = NULL;
	size_t length = 0, room = 0, got = 0;
	do {
		if (length + 65536 + 1 > room) {
			char* grown = realloc(text, room = room ? room * 2 : 131072);
			if (!grown) {
				abort();
			}
			text = grown;
		}
		got = fread(text + length, 1, 65536, f);
		length += got;
	} while (got == 65536);
	bool broken = ferror(f);
	(void)fclose(f);
	text[length] = 0;
	if (broken || !length || text[length - 1] != '\n' ||
		strlen(text) != length) {
		fail(error, size, "truncated or not text", NULL);
		free(text);
		return NULL;
	}
	return text;
}

static char* next_line(char** at) {
	char *line = *at, *end = strchr(line, '\n');
	if (!end) {
		return NULL;
	}
	*end = 0;
	*at = end + 1;
	return line;
}

static bool parse_op(const char* line, IrOp* op, char* error, size_t size) {
	char token[64];
	const char* types = NULL;
	*op = (IrOp){.code = IR_OPS};
	for (int k = 0;; k++) {
		size_t n = 0;
		while (line[n] && line[n] != ' ') {
			n++;
		}
		if (!n || k > IR_MAX_ARGS) {
			return fail(error, size, "bad spacing or too many operands", NULL);
		}
		if (n >= sizeof token) {
			return fail(error, size, "bad operand", NULL);
		}
		memcpy(token, line, n);
		token[n] = 0;
		if (!k) {
			for (int c = 0; c < IR_OPS && op->code == IR_OPS; c++) {
				if (*token == *ir_forms[c].name &&
					!strcmp(token, ir_forms[c].name)) {
					op->code = (IrOpcode)c;
				}
			}
			if (op->code == IR_OPS) {
				return fail(error, size, "unknown op", token);
			}
			types = ir_forms[op->code].operands;
		} else {
			size_t at = (size_t)k - 1;
			bool extra = at >= strlen(types);
			bool rmw = extra && at == 4 && op->code == IR_OP_LOAD &&
					   !strcmp(token, "rmw");
			if (rmw) {
				op->args[at] = (IrArg){.kind = IR_ARG_RMW};
			} else if (extra) {
				return fail(error, size, "wrong operand count",
							ir_forms[op->code].name);
			} else if (!parse_arg(types[at], token, &op->args[at])) {
				(void)snprintf(error, size, "bad operand of %s: %s",
							   ir_forms[op->code].name, token);
				return false;
			}
			op->n = k;
		}
		line += n;
		if (!*line) {
			return true;
		}
		line++;
	}
}

static bool add_op(IrBlock* block, const char* line, char* error, size_t size) {
	if (block->nop == block->room) {
		IrOp* grown = realloc(
			block->op, (block->room = block->room ? block->room * 2 : 16) *
						   sizeof *block->op);
		if (!grown) {
			abort();
		}
		block->op = grown;
	}
	return parse_op(line, &block->op[block->nop++], error, size);
}

bool ir_add_op(IrBlock* block, const char* line) {
	char error[128];
	return add_op(block, line, error, sizeof error);
}

static bool parse(Ir* ir, char* at, char* error, size_t size) {
	char *line = next_line(&at), expect[128];
	ir->addressing =
		line && !strcmp(line, IR_MARKED_HEADER) ? IR_MARKED : IR_FIXED;
	if (!line || (ir->addressing == IR_FIXED && strcmp(line, IR_HEADER))) {
		return fail(error, size, "not " IR_HEADER " or " IR_MARKED_HEADER,
					NULL);
	}
	line = next_line(&at);
	if (ir->addressing == IR_MARKED) {
		if (!line || sscanf(line, "base %x", &ir->base) != 1 ||
			ir->base > 0xffff) {
			return fail(error, size, "bad base line", line);
		}
		(void)snprintf(expect, sizeof expect, "base %x", ir->base);
		if (strcmp(line, expect)) {
			return fail(error, size, "bad base line", line);
		}
		line = next_line(&at);
	}
	ir->has_cle = line && !strncmp(line, "cle ", 4);
	if (ir->has_cle) {
		if (sscanf(line, "cle %" SCNx32, &ir->cle_crc) != 1) {
			return fail(error, size, "bad cle line", line);
		}
		(void)snprintf(expect, sizeof expect, "cle %08" PRIx32, ir->cle_crc);
		if (strcmp(line, expect)) {
			return fail(error, size, "bad cle line", line);
		}
		line = next_line(&at);
	}
	if (line && !strncmp(line, "segments ", 9)) {
		char kind[8] = "";
		int fields = sscanf(line, "segments %u %7s", &ir->segments, kind);
		IrAddressing segmented =
			!strcmp(kind, "flat32") ? IR_FLAT32 : IR_SEGMENTS16;
		if (ir->addressing != IR_FIXED || fields < 1 || !ir->segments ||
			ir->segments >
				(segmented == IR_FLAT32 ? IR_FLAT32_SEGMENTS : 0xffff)) {
			return fail(error, size, "bad segments line", line);
		}
		ir->addressing = segmented;
		(void)snprintf(expect, sizeof expect, "segments %u%s", ir->segments,
					   ir->addressing == IR_FLAT32 ? " flat32" : "");
		if (strcmp(line, expect)) {
			return fail(error, size, "bad segments line", line);
		}
		line = next_line(&at);
	}
	if (!line ||
		sscanf(line, "range %" SCNx32 " %" SCNx32, &ir->lo, &ir->hi) != 2) {
		return fail(error, size, "bad range line", line);
	}
	(void)snprintf(expect, sizeof expect, "range %" PRIx32 " %" PRIx32, ir->lo,
				   ir->hi);
	if (strcmp(line, expect)) {
		return fail(error, size, "bad range line", line);
	}
	line = next_line(&at);
	if (!line || sscanf(line, "reloc_exits %u", &ir->reloc_exits) != 1) {
		return fail(error, size, "bad reloc_exits line", line);
	}
	(void)snprintf(expect, sizeof expect, "reloc_exits %u", ir->reloc_exits);
	if (strcmp(line, expect)) {
		return fail(error, size, "bad reloc_exits line", line);
	}
	int room = 0;
	while ((line = next_line(&at)) && !strncmp(line, "block ", 6)) {
		unsigned key = 0, next = 0, icount = 0, proc = 0, seed = 0;
		char kind[8];
		if (sscanf(line, "block %x %7s %x %u %u %u", &key, kind, &next, &icount,
				   &proc, &seed) != 6 ||
			proc > 1 || seed > 1) {
			return fail(error, size, "bad block line", line);
		}
		(void)snprintf(expect, sizeof expect, "block %08x %s %08x %u %u %u",
					   key, kind, next, icount, proc, seed);
		int k = 0;
		while (k < 3 && strcmp(kind, kinds[k])) {
			k++;
		}
		if (k == 3 || strcmp(line, expect)) {
			return fail(error, size, "bad block line", line);
		}
		if (ir->nblock == room) {
			IrBlock* grown = realloc(
				ir->block, (room = room ? room * 2 : 1024) * sizeof *ir->block);
			if (!grown) {
				abort();
			}
			ir->block = grown;
		}
		IrBlock* block = &ir->block[ir->nblock++];
		*block = (IrBlock){.key = key,
						   .next = next,
						   .kind = (IrKind)k,
						   .icount = icount,
						   .proc = proc,
						   .seed = seed};
		for (;;) {
			line = next_line(&at);
			if (!line) {
				return fail(error, size, "truncated block", NULL);
			}
			if (!strcmp(line, "end")) {
				break;
			}
			if (strncmp(line, "  ", 2)) {
				return fail(error, size, "bad line", line);
			}
			char where[32], detail[160];
			if (!add_op(block, line + 2, detail, sizeof detail)) {
				(void)snprintf(where, sizeof where, "block %08x", key);
				return fail(error, size, where, detail);
			}
		}
	}
	if (!line) {
		return fail(error, size, "truncated, no blocks line", NULL);
	}
	(void)snprintf(expect, sizeof expect, "blocks %d", ir->nblock);
	if (strcmp(line, expect)) {
		return fail(error, size, "bad blocks line", line);
	}
	if (*at) {
		return fail(error, size, "text after the blocks line", NULL);
	}
	return true;
}

Ir* ir_read(const char* path, char* error, size_t size) {
	char* text = read_text(path, error, size);
	if (!text) {
		return NULL;
	}
	Ir* ir = calloc(1, sizeof *ir);
	if (!ir) {
		abort();
	}
	bool good = parse(ir, text, error, size) && ir_validate(ir, error, size);
	free(text);
	if (good) {
		return ir;
	}
	ir_free(ir);
	return NULL;
}

enum { TEXT = 1 << 16, LINE = 32 * (IR_MAX_ARGS + 2) };

static char* flush_if_full(FILE* f, char* text, char* at) {
	if (at - text <= TEXT - LINE) {
		return at;
	}
	(void)fwrite(text, 1, (size_t)(at - text), f);
	return text;
}

bool ir_print(const Ir* ir, FILE* f) {
	char text[TEXT], *at = text;
	if (ir->addressing == IR_MARKED) {
		(void)fprintf(f, IR_MARKED_HEADER "\nbase %x\n", ir->base);
	} else {
		(void)fputs(IR_HEADER "\n", f);
	}
	if (ir->has_cle) {
		(void)fprintf(f, "cle %08" PRIx32 "\n", ir->cle_crc);
	}
	if (ir_has_segments(ir->addressing)) {
		(void)fprintf(f, "segments %u%s\n", ir->segments,
					  ir->addressing == IR_FLAT32 ? " flat32" : "");
	}
	(void)fprintf(f, "range %" PRIx32 " %" PRIx32 "\nreloc_exits %u\n", ir->lo,
				  ir->hi, ir->reloc_exits);
	for (int i = 0; i < ir->nblock; i++) {
		const IrBlock* block = &ir->block[i];
		at = flush_if_full(f, text, at);
		at += snprintf(at, LINE,
					   "block %08" PRIx32 " %s %08" PRIx32 " %u %d %d\n",
					   block->key, kinds[block->kind], block->next,
					   block->icount, block->proc, block->seed);
		for (int j = 0; j < block->nop; j++) {
			const IrOp* op = &block->op[j];
			at = flush_if_full(f, text, at);
			at = put_text(put_text(at, "  "), ir_forms[op->code].name);
			for (int k = 0; k < op->n; k++) {
				at = put_arg(put_text(at, " "), &op->args[k]);
			}
			at = put_text(at, "\n");
		}
		at = put_text(flush_if_full(f, text, at), "end\n");
	}
	(void)fwrite(text, 1, (size_t)(at - text), f);
	(void)fprintf(f, "blocks %d\n", ir->nblock);
	return !fflush(f) && !ferror(f);
}

bool ir_write(const Ir* ir, const char* path, char* error, size_t size) {
	Publish p;
	if (!publish_open(&p, path)) {
		return fail(error, size, "cannot write", strerror(errno));
	}
	if (!publish_close(&p, ir_print(ir, p.file))) {
		return fail(error, size, "cannot write", path);
	}
	return true;
}

static uint32_t rebase_key(uint32_t key, unsigned delta) {
	return (((key >> 16) + delta) & 0xffff) << 16 | (key & 0xffff);
}

bool ir_bind_base(Ir* ir, unsigned base, char* error, size_t size) {
	if (ir->addressing != IR_MARKED) {
		return fail(error, size, "the IR has no load-address marks", NULL);
	}
	unsigned delta = (base - ir->base) & 0xffff;
	int64_t shift = ((int64_t)base - ir->base) * 16;
	if ((int64_t)ir->lo + shift < 0) {
		return fail(error, size, "the program does not fit at that segment",
					NULL);
	}
	bool built = LIN(IR_BUILT) < ir->lo || LIN(IR_BUILT) >= ir->hi;
	ir->lo = (uint32_t)(ir->lo + shift);
	ir->hi = (uint32_t)(ir->hi + shift);
	for (int i = 0; i < ir->nblock; i++) {
		IrBlock* block = &ir->block[i];
		if (!built || block->key != IR_BUILT) {
			block->key = rebase_key(block->key, delta);
			block->next = rebase_key(block->next, delta);
		}
		for (int j = 0; j < block->nop; j++) {
			for (int k = 0; k < block->op[j].n; k++) {
				IrArg* a = &block->op[j].args[k];
				uint32_t v = (uint32_t)a->value;
				if (a->kind == IR_ARG_MOVING_KEY) {
					bool stays = built && v == IR_BUILT;
					*a = (IrArg){.value = stays ? v : rebase_key(v, delta),
								 .kind = IR_ARG_KEY};
				} else if (a->kind == IR_ARG_SELECTOR) {
					*a = (IrArg){.value = (v + delta) & 0xffff,
								 .kind = IR_ARG_CONST};
				} else if (a->kind == IR_ARG_PARAGRAPH) {
					*a = (IrArg){.value = (((v >> 4) + delta) & 0xffff) << 4,
								 .kind = IR_ARG_CONST};
				}
			}
		}
	}
	ir->addressing = IR_FIXED;
	ir->base = 0;
	return ir_validate(ir, error, size);
}

void ir_free(Ir* ir) {
	if (!ir) {
		return;
	}
	for (int i = 0; i < ir->nblock; i++) {
		free(ir->block[i].op);
	}
	free(ir->block);
	free(ir);
}
