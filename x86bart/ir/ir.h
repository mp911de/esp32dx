#ifndef BART_IR_H
#define BART_IR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define IR_HEADER "bart-ir 1"
#define IR_MARKED_HEADER "bart-ir 2"
#define IR_MAX_ARGS 11
#define IR_MAX_TEMPS 512
#define IR_MAX_LABELS 65536
#define IR_FLAT32_SHIFT 20
#define IR_FLAT32_OFFSET 0xfffffu
#define IR_FLAT32_SEGMENTS 4095u
#define IR_OBJECTS 4

typedef enum { IR_CODE, IR_REP, IR_INTERP } IrKind;

typedef enum {
	IR_OP_INSN,
	IR_OP_LABEL,
	IR_OP_BR,
	IR_OP_BRCOND,
	IR_OP_MOV,
	IR_OP_SETCOND,
	IR_OP_MOVCOND,
	IR_OP_ADD,
	IR_OP_SUB,
	IR_OP_MUL,
	IR_OP_AND,
	IR_OP_OR,
	IR_OP_XOR,
	IR_OP_SHL,
	IR_OP_SHR,
	IR_OP_SAR,
	IR_OP_ROTL,
	IR_OP_ROTR,
	IR_OP_ANDC,
	IR_OP_ORC,
	IR_OP_EQV,
	IR_OP_NOT,
	IR_OP_NEG,
	IR_OP_SEXT8,
	IR_OP_SEXT16,
	IR_OP_ZEXT8,
	IR_OP_ZEXT16,
	IR_OP_SEXT32,
	IR_OP_ZEXT32,
	IR_OP_LO32,
	IR_OP_HI32,
	IR_OP_BSWAP32,
	IR_OP_DEPOSIT,
	IR_OP_EXTRACT,
	IR_OP_SEXTRACT,
	IR_OP_EXTRACT2,
	IR_OP_CLZ,
	IR_OP_CTZ,
	IR_OP_GETENV,
	IR_OP_SETENV,
	IR_OP_LOAD,
	IR_OP_STORE,
	IR_OP_FLAGS_ALL,
	IR_OP_FLAGS_C,
	IR_OP_READ_EFLAGS,
	IR_OP_DIV,
	IR_OP_IDIV,
	IR_OP_AAM,
	IR_OP_AAD,
	IR_OP_AAA,
	IR_OP_AAS,
	IR_OP_DAA,
	IR_OP_DAS,
	IR_OP_RCL,
	IR_OP_RCR,
	IR_OP_LCALL16,
	IR_OP_LEAVE,
	IR_OP_JUMP,
	IR_OP_REP,
	IR_OP_NATIVE_IRET,
	IR_OP_NATIVE_INT,
	IR_OP_NATIVE_POPF,
	IR_OP_NATIVE_STI,
	IR_OP_SYSTEM,
	IR_OP_PORT_READ,
	IR_OP_PORT_WRITE,
	IR_OP_INTERP,
	IR_OP_FETCH,
	IR_OP_FETCH_TO,
	IR_OP_PLACE,
	IR_OP_PEEK,
	IR_OP_COVERS,
	IR_OP_COUNT,
	IR_OP_BUILT,
	IR_OPS,
} IrOpcode;

enum {
	IR_ANNOTATION = 1,
	IR_PURE = 2,
	IR_MAY_FAULT = 4,
	IR_CONTROL = 8,
	IR_NAMED_WRITES = 16,
	IR_FLAGS_CALC = 32,
	IR_ACCESS = 64,
	IR_SIZED = 128,
	IR_STEPS = 256
};

typedef struct IrForm {
	IrOpcode code;
	const char *name, *operands;
	unsigned flags;
	int dest;
	unsigned reads;
} IrForm;

typedef enum {
	IR_ARG_NONE,
	IR_ARG_NUMBER,
	IR_ARG_HEX,
	IR_ARG_KEY,
	IR_ARG_MOVING_KEY,
	IR_ARG_TEMP,
	IR_ARG_REG,
	IR_ARG_CONST,
	IR_ARG_WIDE,
	IR_ARG_SELECTOR,
	IR_ARG_PARAGRAPH,
	IR_ARG_COND,
	IR_ARG_FIELD,
	IR_ARG_LOAD,
	IR_ARG_LETTER,
	IR_ARG_SEGMENT,
	IR_ARG_RMW,
} IrArgKind;

enum {
	IR_EAX,
	IR_ECX,
	IR_EDX,
	IR_EBX,
	IR_ESP,
	IR_EBP,
	IR_ESI,
	IR_EDI,
	IR_EIP,
	IR_CC_DST,
	IR_CC_SRC,
	IR_CC_SRC2,
	IR_CC_OP,
	IR_ES_BASE,
	IR_CS_BASE,
	IR_SS_BASE,
	IR_DS_BASE,
	IR_FS_BASE,
	IR_GS_BASE,
	IR_OBJECT0,
	IR_OBJECT1,
	IR_OBJECT2,
	IR_OBJECT3,
	IR_REGS
};

enum {
	IR_NEVER,
	IR_ALWAYS,
	IR_EQ,
	IR_NE,
	IR_LT,
	IR_GE,
	IR_LE,
	IR_GT,
	IR_LTU,
	IR_GEU,
	IR_LEU,
	IR_GTU,
	IR_CONDS
};

enum {
	IR_SEL0,
	IR_SEL1,
	IR_SEL2,
	IR_SEL3,
	IR_SEL4,
	IR_SEL5,
	IR_EFLAGS,
	IR_DF,
	IR_IGNORED,
	IR_FIELDS
};

#define IR_BUILT 0xffff0000u
enum {
	IR_BUILT_LOAD,
	IR_BUILT_BYTES,
	IR_BUILT_UP,
	IR_BUILT_VALUE,
	IR_BUILT_HOLE,
	IR_BUILT_READ,
	IR_BUILT_VALUE_REG,
	IR_BUILT_INDEX_REG,
	IR_BUILT_BASE_REG
};
enum { IR_8U, IR_8S, IR_16U, IR_16S, IR_32U, IR_32S, IR_LOADS };
enum { IR_B, IR_W, IR_L, IR_LETTERS };
enum { IR_ES, IR_CS, IR_SS, IR_DS, IR_FS, IR_GS, IR_SEGMENTS };

typedef struct {
	uint64_t value;
	uint32_t kind, wide;
} IrArg;

typedef struct {
	IrOpcode code;
	int n;
	IrArg args[IR_MAX_ARGS];
} IrOp;

typedef struct {
	uint32_t key, next;
	IrKind kind;
	unsigned icount;
	bool proc, seed;
	IrOp* op;
	int nop, room;
} IrBlock;

typedef enum { IR_FIXED, IR_MARKED, IR_SEGMENTS16, IR_FLAT32 } IrAddressing;

typedef struct Ir {
	uint32_t lo, hi;
	unsigned reloc_exits;
	IrAddressing addressing;
	unsigned base;
	bool has_cle;
	uint32_t cle_crc;
	unsigned segments;
	IrBlock* block;
	int nblock;
} Ir;

extern const IrForm ir_forms[IR_OPS];

static inline bool ir_has_segments(IrAddressing addressing) {
	return addressing == IR_SEGMENTS16 || addressing == IR_FLAT32;
}

static inline uint32_t ir_segment(const Ir* ir, uint32_t key) {
	return key >> (ir->addressing == IR_FLAT32 ? IR_FLAT32_SHIFT : 16);
}

static inline uint32_t ir_offset(const Ir* ir, uint32_t key) {
	return key & (ir->addressing == IR_FLAT32 ? IR_FLAT32_OFFSET : 0xffff);
}

bool ir_check_op(const IrOp* op, IrAddressing addressing, char* error,
				 size_t size);
bool ir_add_op(IrBlock* block, const char* line);
int ir_arg_text(const IrArg* arg, char* text, size_t size);
Ir* ir_read(const char* path, char* error, size_t size);
bool ir_validate(const Ir* ir, char* error, size_t size);
bool ir_bind_base(Ir* ir, unsigned base, char* error, size_t size);
bool ir_print(const Ir* ir, FILE* f);
bool ir_write(const Ir* ir, const char* path, char* error, size_t size);
void ir_free(Ir* ir);

#endif
