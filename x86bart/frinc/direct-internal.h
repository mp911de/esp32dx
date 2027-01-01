#ifndef BART_DIRECT_INTERNAL_H
#define BART_DIRECT_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "../runtime/aot_system.h"
#include "bartfile.h"
#include "direct.h"
#include "ir.h"

enum { GPRS = 8, MAX_SOURCES = 4, MAX_PARAMS = 5, CELLS = 32, FIRST_SLOT = 32, SLOTS = 224 };

typedef enum { V_NONE, V_REG, V_LOW, V_TEMP, V_CROSS, V_CONST, V_SELECTOR, V_PARAGRAPH, V_PARAM } ValKind;
typedef enum { P_SIGNED, P_UNSIGNED, P_WORD, P_BYTE, P_SELECTOR, P_PARAGRAPH } ParamKind;

typedef struct {
    uint8_t kind, param;
    uint16_t zero;
    uint32_t v;
} Val;

typedef enum {
    O_NONE,
    O_MOV,
    O_ADD,
    O_SUB,
    O_MUL,
    O_MULHU,
    O_AND,
    O_OR,
    O_XOR,
    O_SHL,
    O_SHR,
    O_SAR,
    O_ZEXT8,
    O_ZEXT16,
    O_SEXT8,
    O_SEXT16,
    O_NOT,
    O_NEG,
    O_LOW,
    O_FULL,
    O_WIDE,
    O_DEPOSIT8,
    O_DEPOSIT8_HIGH,
    O_DEPOSIT16,
    O_EXTRACT_HIGH,
    O_SETCOND,
    O_MOVCOND,
    O_GETENV,
    O_SETENV,
    O_LOAD,
    O_LOAD_RMW,
    O_STORE,
    O_PLACE,
    O_PEEK,
    O_KEEP,
    O_PURE,
    O_STATE,
    O_GETX,
    O_SETX,
    O_RET,
    O_LEAVE,
    O_INTERP,
    O_JUMP,
    O_BRCOND,
    O_SPLIT,
    O_BEGIN,
} OpCode;

typedef struct {
    uint8_t code, n, sub, zero;
    uint32_t aux;
    Val d, s[MAX_SOURCES];
} Op;

typedef struct {
    Op *op;
    int n, room;
} Ops;

typedef struct {
    IrOpcode code;
    uint8_t size, string, segment, equal;
} Helper;

typedef enum { T_LEAVE, T_INTERP, T_JUMP, T_BRANCH } TermKind;

typedef struct {
    uint32_t to;
    bool inner;
} Target;

typedef struct {
    TermKind kind;
    int cond;
    Val x, y;
    Target taken, next;
} Term;

typedef struct {
    const IrBlock *ir;
    bool inner;
    int count, nip;
    uint32_t *ip;
    Ops *part;
    int *own, npart;
    Term term;
} Block;

typedef struct {
    const Op *op;
    int n, params;
    uint8_t param[MAX_PARAMS];
} Shape;

typedef enum {
    R_LABEL,
    R_MV,
    R_LI,
    R_ADD,
    R_SUB,
    R_MUL,
    R_MULHU,
    R_AND,
    R_OR,
    R_XOR,
    R_SLL,
    R_SRL,
    R_SRA,
    R_SLT,
    R_SLTU,
    R_ADDI,
    R_ANDI,
    R_ORI,
    R_XORI,
    R_SLTI,
    R_SLTIU,
    R_SLLI,
    R_SRLI,
    R_SRAI,
    R_NOT,
    R_LB,
    R_LBU,
    R_LH,
    R_LHU,
    R_LW,
    R_SB,
    R_SH,
    R_SW,
    R_BEQZ,
    R_BNEZ,
    R_BEQ,
    R_BNE,
    R_BLT,
    R_BGE,
    R_BLTU,
    R_BGEU,
    R_RET,
    R_LINK_T0,
    R_LINK_RA,
    R_GOTO,
    R_LEAVE,
    R_SLOW,
    R_AGAIN,
} RvCode;

typedef struct {
    uint8_t code, a, b, c;
    int32_t imm;
} Rv;

typedef struct {
    Rv *rv;
    int n, size, data;
    const char *why;
} Code;

typedef struct {
    Shape shape;
    Code code;
    int pattern;
    long count;
    Val value[MAX_PARAMS];
} Item;

typedef struct {
    Shape shape;
    Code code;
    long uses;
} Body;

typedef struct {
    Item *item;
    int nitem;
    Body *body;
    int nbody;
} Pick;

enum {
    REG_ZERO = 0, REG_RA = 1, REG_T0 = 5, REG_T1 = 6, REG_S0 = 8, REG_A0 = 10, REG_A1 = 11, REG_A4 = 14, REG_A6 = 16, REG_T2 = 7, REG_S10 = 26, REG_S11 = 27, REG_T3 = 28,
};

enum {
    AT_CS_BASE = 56, AT_STEPS = 108, AT_RS = 116, AT_OK = 128, AT_ARGS = BARTFILE_ARGS, AT_CELLS = BARTFILE_CELLS, AT_SAVE = BARTFILE_SAVED, AT_CELL_VALUE = BARTFILE_VALUE,
};

enum { SYM_MEMORY = 0, SYM_HELPER = 96, SYM_CHECK = 1024, SYM_GUARD, SYM_INTERP, SYM_NEAR_LOAD, SYM_NEAR_STORE, SYM_VIDEO, SYM_DRAWN = SYM_VIDEO + 2, SYM_NEAR_STACK, SYM_BODY = 2048, SYM_KEEP_RA = 1 << 20, SYM_INLINE = 1 << 21, SYM_BYTE = 1 << 22, SYM_FLAGS = SYM_KEEP_RA | SYM_INLINE | SYM_BYTE };
enum { LOADED_BYTES = 4 };
enum { MEMORY_ROUTINES = 9, NO_SEGMENT = 7 };

enum { OPEN_LABEL = 1 << 16, VIDEO_LABEL = 1 << 17, DRAWN_LABEL, LATE_LABEL, LEFT_LABEL };

typedef struct {
    int block, from, to, hot, gain, bytes, place, again;
    bool more, opened, video;
    double worth, heat;
    Code body, stub;
} Trace;

_Noreturn void give_up(const char *format, ...);
void *take(size_t size);
void *xrealloc(void *old, size_t size);
void push(Ops *list, Op op);
void ops_recycle(const Ops *list);
void lower_reset(void);
void trace_reset(void);

typedef struct {
    Code body, stub;
    int *u, n;
    bool leaves;
} Run;

typedef struct {
    int block, from, run;
} Site;

typedef struct {
    Run *run;
    Site *site;
    int nrun, nsite;
} Shared;

static inline bool same(Val a, Val b) { return a.kind == b.kind && a.v == b.v && a.param == b.param; }
static inline int mask_shift(uint32_t v) { return v > 2047 && !(v & (v + 1)) ? __builtin_clz(v) : 0; }
static inline Val val(ValKind kind, uint32_t v) { return (Val){ .kind = (uint8_t)kind, .v = v }; }
static inline bool is_zero(Val a) { return a.kind == V_CONST && !a.v; }
static inline bool fits(int32_t v, int bits) { return v >= -(1 << (bits - 1)) && v < 1 << (bits - 1); }

bool is_gpr(Val a);
bool is_fixed(Val a);
int fixed_register(uint32_t reg);
int state_offset(uint32_t reg);
int field_offset(uint32_t field);

enum { HELD = IR_REGS, HELDS = 2, FIELD_RS = IR_FIELDS, FLAT_OK = 0xfffffffd, STACK = 2, IRET = 0xcf };

int helper_id(Helper helper);
const Helper *helper_at(int id);
int helper_count(void);
bool is_pure(int id);
const char *helper_name(int id, char name[32]);
enum { CC_ADC = 10, CC_SBB = 18, CC_LOGIC = 22 };

int lower_block(const Ir *ir, const IrBlock *in, Block **out);
int position(const Ir *ir, uint32_t key);
bool find_built(const IrBlock *b);
void print_built(FILE *out);
extern bool full_registers, segmented, paged, timer_clock;
extern bool memory_used[NO_SEGMENT * MEMORY_ROUTINES], near_stack_used[2], byte_load_used[2];
extern unsigned flat_segments;
extern bool own_stack;
extern const uint8_t *const *segment_image;

int text_size(const Rv *rv);
Code generate(const Op *op, int n, const uint8_t *param, int params, bool body, bool fast);
void print_charge(FILE *f, int count);
void print_uncharged(FILE *f);
void print_rv(FILE *f, const Rv *rv, const char *scope, int id);
const char *symbol_name(int symbol, char name[48]);

int param_bytes(int kind);
Shape canonical(const Ops *ops);
Pick pick_bodies(const Block *block, int nblock, int *use);
double *find_heat(const Ir *ir, const int *function);
int choose_traces(const Block *block, int nblock, const Ir *ir, const double *heat, const Pick *pick, const int *use, long room, Trace **out, int *nopen, long *grown);
Shared share_runs(const Block *block, int nblock, const Ir *ir, const double *heat, const Pick *pick, const int *use, const Trace *trace, int ntrace, long room, long *grown);

#endif
