#include <stdlib.h>
#include <string.h>
#include "direct-internal.h"
#include "qgen.h"

typedef struct {
    int part;
    Op op;
} Placed;

typedef struct {
    Placed *item;
    int n, room;
} Flat;

enum { HIGH = IR_MAX_TEMPS, CALL_TEMPS = 2 * IR_MAX_TEMPS, WORK_TEMPS = CALL_TEMPS + 8, NAMES = WORK_TEMPS + 48 };

static const uint32_t ALL = 0xffffffff;
static Helper helpers[256];
static int nhelper;
static Flat flat, spare;
static uint32_t *need, *result, *width;
static int *last, *born, *held, *cell, *copied, *copy;
static int *upper, *upper_age, age[GPRS];
static int64_t *kind;
static Val *stand;
static int temps, room, nkind, nstand;
static uint32_t at_key;
static bool goes_on;
bool full_registers, segmented, paged, timer_clock;
bool memory_used[NO_SEGMENT * MEMORY_ROUTINES], near_stack_used[2], byte_load_used[2];
unsigned flat_segments;
bool own_stack;
const uint8_t *const *segment_image;
static uint8_t behind[IR_MAX_TEMPS], reach;
static int blockcells;
static bool tight;

bool is_gpr(Val a) { return a.kind == V_REG && a.v < GPRS; }

int fixed_register(uint32_t reg)
{
    static const uint8_t home[IR_REGS + HELDS] = { [HELD] = 12, [HELD + 1] = 13, [IR_EAX] = 9, [IR_ECX] = 18, [IR_EDX] = 19, [IR_EBX] = 20, [IR_ESP] = 21, [IR_EBP] = 22,
                                           [IR_ESI] = 23, [IR_EDI] = 24, [IR_CC_DST] = 31, [IR_CC_SRC] = 30, [IR_CC_OP] = 29,
                                           [IR_ES_BASE] = 17, [IR_SS_BASE] = 25, [IR_DS_BASE] = 28,
                                           [IR_OBJECT0] = 17, [IR_OBJECT1] = 25, [IR_OBJECT2] = 28 };
    return full_registers && home[reg] == REG_T3 ? 0 : home[reg];
}

bool is_fixed(Val a) { return a.kind == V_REG && fixed_register(a.v); }

int state_offset(uint32_t reg)
{
    static const uint16_t offset[IR_REGS] = { 0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64, 68, 72,
                                              BARTFILE_OBJECT, BARTFILE_OBJECT + 4, BARTFILE_OBJECT + 8, BARTFILE_OBJECT + 12 };
    return offset[reg];
}

int field_offset(uint32_t field)
{
    static const uint16_t offset[IR_FIELDS + 1] = { 76, 80, 84, 88, 92, 96, 100, 112, [FIELD_RS] = AT_RS };
    return offset[field];
}

int helper_id(Helper h)
{
    for (int i = 0; i < nhelper; i++) if (!memcmp(&helpers[i], &h, sizeof h)) return i;
    if (nhelper == sizeof helpers / sizeof *helpers) give_up("more kinds of helper than the direct back end holds");
    helpers[nhelper] = h;
    return nhelper++;
}

const Helper *helper_at(int id) { return &helpers[id]; }
int helper_count(void) { return nhelper; }

bool is_pure(int id)
{
    const IrOpcode code = helpers[id].code;
    return code == IR_OP_FLAGS_ALL || code == IR_OP_FLAGS_C || code == IR_OP_CLZ || code == IR_OP_CTZ;
}

const char *helper_name(int id, char name[32])
{
    static const char *const segment[] = { "es", "cs", "ss", "ds", "fs", "gs" };
    const Helper *h = &helpers[id];
    if (h->equal && h->string && is_pure(id)) snprintf(name, 32, "flags_%u", h->string);
    else if (h->equal && is_pure(id)) snprintf(name, 32, "%s", h->code == IR_OP_FLAGS_C ? "carry" : "flags");
    else if (h->code == IR_OP_REP) snprintf(name, 32, "rep_%02x_%u_%s_%u", h->string, h->size, segment[h->segment], h->equal);
    else if (h->code == IR_OP_SYSTEM) snprintf(name, 32, h->size ? "system_%02x_%u" : "system_%02x", h->string, h->size);
    else if (h->code == IR_OP_PORT_READ || h->code == IR_OP_PORT_WRITE) snprintf(name, 32, "%s_%u", ir_forms[h->code].name, h->size);
    else if (h->code == IR_OP_DIV || h->code == IR_OP_IDIV || h->code == IR_OP_RCL || h->code == IR_OP_RCR)
        snprintf(name, 32, "%s%c", ir_forms[h->code].name, "bwl"[h->size]);
    else if (h->code == IR_OP_GETENV) snprintf(name, 32, "limit_%s_%u_%u", segment[h->segment], h->size, h->equal);
    else snprintf(name, 32, "%s", ir_forms[h->code].name);
    return name;
}

static int segment_of(const IrArg *a) { return a->kind == IR_ARG_REG && a->value >= IR_ES_BASE && a->value <= IR_GS_BASE ? (int)a->value - IR_ES_BASE : -1; }
static bool always_zero(const IrArg *a) { return paged ? segment_of(a) >= 0 : full_registers && (a->value == IR_ES_BASE || a->value == IR_SS_BASE || a->value == IR_DS_BASE); }

static Val source(const IrArg *a)
{
    if (a->kind == IR_ARG_REG && always_zero(a)) return val(V_CONST, 0);
    if (a->kind == IR_ARG_REG) return val(V_REG, (uint32_t)a->value);
    if (a->kind == IR_ARG_TEMP && !a->wide) return val(V_TEMP, (uint32_t)a->value);
    if (a->kind == IR_ARG_CONST) return val(V_CONST, (uint32_t)a->value);
    if (a->kind == IR_ARG_SELECTOR) return val(V_SELECTOR, (uint32_t)a->value);
    if (a->kind == IR_ARG_PARAGRAPH) return val(V_PARAGRAPH, (uint32_t)a->value);
    char text[64];
    ir_arg_text(a, text, sizeof text);
    give_up("the direct back end does not know the operand %s", text);
}

static _Noreturn void unknown(const IrOp *p)
{
    char text[256];
    int n = snprintf(text, sizeof text, "%s", ir_forms[p->code].name);
    for (int i = 0; i < p->n && n < 200; i++) {
        text[n++] = ' ';
        ir_arg_text(&p->args[i], text + n, sizeof text - (size_t)n);
        n += (int)strlen(text + n);
    }
    give_up("the direct back end does not know the operation '%s' in block %08x", text, at_key);
}

static Op make(OpCode code, Val d, int n, const Val *s)
{
    Op o = { .code = (uint8_t)code, .n = (uint8_t)n, .d = d };
    for (int i = 0; i < n; i++) o.s[i] = s[i];
    return o;
}

#define OP(code, d, ...) make(code, d, (int)(sizeof((Val[]){ __VA_ARGS__ }) / sizeof(Val)), (Val[]){ __VA_ARGS__ })
static const Val NONE;

static Op with(Op o, unsigned sub, uint32_t aux)
{
    o.sub = (uint8_t)sub;
    o.aux = aux;
    return o;
}

static Op state(Val d, Helper h, int n, const Val *s) { return with(make(O_STATE, d, n, s), 0, (uint32_t)helper_id(h)); }

static void far_call(Ops *out, const IrOp *p)
{
    const Val selector = source(&p->args[0]), target = source(&p->args[1]), back = source(&p->args[2]);
    const Val esp = val(V_REG, IR_ESP), ss = val(V_REG, IR_SS_BASE);
    Val t[8];
    for (uint32_t i = 0; i < 8; i++) t[i] = val(V_TEMP, CALL_TEMPS + i);
    if (selector.kind == V_TEMP && target.kind == V_TEMP) push(out, make(O_SPLIT, NONE, 0, NULL));
    push(out, with(make(O_GETENV, t[0], 0, NULL), 0, IR_SEL1));
    push(out, OP(O_ADD, t[1], esp, val(V_CONST, -2u)));
    push(out, OP(O_ZEXT16, t[2], t[1]));
    push(out, OP(O_ADD, t[3], t[2], ss));
    push(out, with(OP(O_STORE, NONE, t[0], t[3]), 0, 16));
    push(out, OP(O_ADD, t[4], esp, val(V_CONST, -4u)));
    push(out, OP(O_ZEXT16, t[5], t[4]));
    push(out, OP(O_ADD, t[6], t[5], ss));
    push(out, with(OP(O_STORE, NONE, back, t[6]), 0, 16));
    push(out, OP(O_DEPOSIT16, esp, esp, t[4]));
    push(out, OP(O_MOV, val(V_REG, IR_EIP), target));
    push(out, OP(O_ZEXT16, t[7], selector));
    push(out, with(OP(O_SETENV, NONE, t[7]), 0, IR_SEL1));
    push(out, OP(O_SHL, val(V_REG, IR_CS_BASE), t[7], val(V_CONST, 4)));
}

typedef struct {
    Val lo, hi;
} Pair;

static uint32_t work_temps;

static Val work(void)
{
    if (work_temps == NAMES - 1) give_up("block %08x has an operation with too many steps", at_key);
    return val(V_TEMP, work_temps++);
}

static Val number(uint32_t v) { return val(V_CONST, v); }

static Val calc(Ops *out, OpCode code, Val a, Val b)
{
    if (a.kind == V_CONST && b.kind == V_CONST) {
        const uint32_t x = a.v, y = b.v;
        switch (code) {
        case O_ADD: return number(x + y);
        case O_SUB: return number(x - y);
        case O_MUL: return number(x * y);
        case O_MULHU: return number((uint32_t)((uint64_t)x * y >> 32));
        case O_AND: return number(x & y);
        case O_OR: return number(x | y);
        case O_XOR: return number(x ^ y);
        case O_SHL: return number(x << (y & 31));
        case O_SHR: return number(x >> (y & 31));
        case O_SAR: return number((uint32_t)((int32_t)x >> (y & 31)));
        default: break;
        }
    }
    const bool product = code == O_AND || code == O_MUL || code == O_MULHU, shift = code == O_SHL || code == O_SHR || code == O_SAR;
    if ((product && (is_zero(a) || is_zero(b))) || (shift && is_zero(a))) return number(0);
    if (is_zero(b) && !product) return a;
    if (is_zero(a) && (code == O_ADD || code == O_OR || code == O_XOR)) return b;
    const Val t = work();
    push(out, OP(code, t, a, b));
    return t;
}

static Val one(Ops *out, OpCode code, Val a)
{
    const Val t = work();
    push(out, OP(code, t, a));
    return t;
}

static Val test(Ops *out, unsigned cond, Val a, Val b)
{
    const Val t = work();
    push(out, with(OP(O_SETCOND, t, a, b), cond, 0));
    return t;
}

static Val pick(Ops *out, unsigned cond, Val a, Val b, Val yes, Val no)
{
    const Val t = work();
    push(out, with(OP(O_MOVCOND, t, a, b, yes, no), cond, 0));
    return t;
}

static Val either(Ops *out, Val a, Val b) { return calc(out, O_OR, a, b); }

static bool wide_value(const IrArg *a) { return a->kind == IR_ARG_WIDE || (a->kind == IR_ARG_TEMP && a->wide); }

static Pair pair(const IrArg *a)
{
    if (a->kind == IR_ARG_WIDE) return (Pair){ number((uint32_t)a->value), number((uint32_t)(a->value >> 32)) };
    if (wide_value(a)) return (Pair){ val(V_TEMP, (uint32_t)a->value), val(V_TEMP, HIGH + (uint32_t)a->value) };
    return (Pair){ source(a), number(0) };
}

static void assign(Ops *out, const IrArg *to, Pair v)
{
    if (!wide_value(to)) {
        push(out, OP(O_MOV, source(to), v.lo));
        return;
    }
    const Pair d = pair(to);
    if (same(v.hi, d.lo)) v.hi = one(out, O_MOV, v.hi);
    push(out, OP(O_MOV, d.lo, v.lo));
    push(out, OP(O_MOV, d.hi, v.hi));
}

static Pair add_pair(Ops *out, Pair a, Pair b)
{
    const Val lo = calc(out, O_ADD, a.lo, b.lo);
    return (Pair){ lo, calc(out, O_ADD, calc(out, O_ADD, a.hi, b.hi), test(out, IR_LTU, lo, a.lo)) };
}

static Pair subtract_pair(Ops *out, Pair a, Pair b)
{
    const Val borrow = test(out, IR_LTU, a.lo, b.lo);
    return (Pair){ calc(out, O_SUB, a.lo, b.lo), calc(out, O_SUB, calc(out, O_SUB, a.hi, b.hi), borrow) };
}

static Pair multiply_pair(Ops *out, Pair a, Pair b)
{
    const Val hi = calc(out, O_ADD, calc(out, O_MUL, a.lo, b.hi), calc(out, O_MUL, a.hi, b.lo));
    return (Pair){ calc(out, O_MUL, a.lo, b.lo), calc(out, O_ADD, hi, calc(out, O_MULHU, a.lo, b.lo)) };
}

static Pair shift_pair(Ops *out, OpCode code, Pair a, uint32_t n)
{
    n &= 63;
    if (!n) return a;
    if (code == O_SHL) {
        if (n >= 32) return (Pair){ number(0), calc(out, O_SHL, a.lo, number(n - 32)) };
        return (Pair){ calc(out, O_SHL, a.lo, number(n)), either(out, calc(out, O_SHL, a.hi, number(n)), calc(out, O_SHR, a.lo, number(32 - n))) };
    }
    const Val fill = code == O_SAR ? calc(out, O_SAR, a.hi, number(31)) : number(0);
    if (n >= 32) return (Pair){ calc(out, code, a.hi, number(n - 32)), fill };
    return (Pair){ either(out, calc(out, O_SHR, a.lo, number(n)), calc(out, O_SHL, a.hi, number(32 - n))), calc(out, code, a.hi, number(n)) };
}

static Pair shift_by_value(Ops *out, OpCode code, Pair a, Val n)
{
    const Val big = calc(out, O_AND, n, number(32)), rest = one(out, O_NOT, n), zero = number(0);
    if (code == O_SHL) {
        const Val lo = calc(out, O_SHL, a.lo, n);
        const Val hi = either(out, calc(out, O_SHL, a.hi, n), calc(out, O_SHR, calc(out, O_SHR, a.lo, number(1)), rest));
        return (Pair){ pick(out, IR_NE, big, zero, zero, lo), pick(out, IR_NE, big, zero, lo, hi) };
    }
    const Val hi = calc(out, code, a.hi, n), fill = code == O_SAR ? calc(out, O_SAR, a.hi, number(31)) : zero;
    const Val lo = either(out, calc(out, O_SHR, a.lo, n), calc(out, O_SHL, calc(out, O_SHL, a.hi, number(1)), rest));
    return (Pair){ pick(out, IR_NE, big, zero, hi, lo), pick(out, IR_NE, big, zero, fill, hi) };
}

static Val holds(Ops *out, unsigned cond, Pair a, Pair b)
{
    if (cond == IR_EQ || cond == IR_NE)
        return test(out, cond, either(out, calc(out, O_XOR, a.lo, b.lo), calc(out, O_XOR, a.hi, b.hi)), number(0));
    const bool turned = cond == IR_GT || cond == IR_LE || cond == IR_GTU || cond == IR_LEU;
    const bool inverted = cond == IR_GE || cond == IR_LE || cond == IR_GEU || cond == IR_LEU;
    const bool with_sign = cond == IR_LT || cond == IR_GE || cond == IR_GT || cond == IR_LE;
    const Pair x = turned ? b : a, y = turned ? a : b;
    const Val low = test(out, IR_LTU, x.lo, y.lo), high = test(out, with_sign ? IR_LT : IR_LTU, x.hi, y.hi);
    const Val less = pick(out, IR_EQ, x.hi, y.hi, low, high);
    return inverted ? calc(out, O_XOR, less, number(1)) : less;
}

static Val merge(Ops *out, Val a, Val b, uint32_t mask)
{
    return either(out, calc(out, O_AND, a, number(~mask)), calc(out, O_AND, b, number(mask)));
}

static Val rotate(Ops *out, Val a, Val n, bool left)
{
    const OpCode with_n = left ? O_SHL : O_SHR, against = left ? O_SHR : O_SHL;
    if (n.kind == V_CONST) {
        const uint32_t by = n.v & 31;
        return by ? either(out, calc(out, with_n, a, number(by)), calc(out, against, a, number(32 - by))) : a;
    }
    return either(out, calc(out, with_n, a, n), calc(out, against, a, one(out, O_NEG, n)));
}

static bool carry_behind(Ops *out, const IrArg *a)
{
    const uint32_t kind = a[4].kind == IR_ARG_CONST ? (uint32_t)a[4].value : 0;
    const bool add = kind == CC_ADC || kind == CC_ADC + 1;
    if (!add && kind != CC_SBB && kind != CC_SBB + 1) return false;
    const Val mask = number(kind & 1 ? 0xffff : 0xff), result = source(&a[1]), other = source(&a[2]), was = source(&a[3]);
    const Val left = add ? result : calc(out, O_ADD, calc(out, O_ADD, result, other), was);
    const Val right = calc(out, O_ADD, calc(out, O_AND, other, mask), test(out, IR_NE, was, number(0)));
    push(out, OP(O_MOV, source(&a[0]), test(out, IR_LTU, calc(out, O_AND, left, mask), right)));
    return true;
}

static void rotate_carry(Ops *out, Val to, Val from, uint32_t bits, bool left)
{
    const Val flags = val(V_REG, IR_CC_SRC), mask = number(ALL >> (32 - bits)), top = number(bits - 1);
    const Val v = calc(out, O_AND, from, mask), carry = calc(out, O_AND, flags, number(1));
    const Val turned = left ? calc(out, O_AND, either(out, calc(out, O_SHL, v, number(1)), carry), mask)
                            : either(out, calc(out, O_SHR, v, number(1)), calc(out, O_SHL, carry, top));
    const Val next = left ? calc(out, O_SHR, v, top) : calc(out, O_AND, v, number(1));
    const Val over = calc(out, O_SHL, calc(out, O_SHR, calc(out, O_XOR, v, turned), top), number(11));
    push(out, OP(O_MOV, flags, either(out, either(out, calc(out, O_AND, flags, number(~0x801u)), next), over)));
    push(out, OP(O_MOV, to, turned));
}

static Val signs(Ops *out, Val lo) { return calc(out, O_SAR, lo, number(31)); }

static uint64_t field_mask(uint64_t pos, uint64_t len) { return (len == 64 ? ~0ull : (1ull << len) - 1) << pos; }

static bool lower_wide(Ops *out, const IrOp *p)
{
    static const uint8_t direct[IR_OPS] = { [IR_OP_AND] = O_AND, [IR_OP_OR] = O_OR, [IR_OP_XOR] = O_XOR, [IR_OP_ANDC] = O_AND, [IR_OP_ORC] = O_OR,
                                            [IR_OP_EQV] = O_XOR, [IR_OP_SHL] = O_SHL, [IR_OP_SHR] = O_SHR, [IR_OP_SAR] = O_SAR };
    const IrArg *a = p->args;
    const IrOpcode c = p->code;
    const bool narrow_source = c == IR_OP_SEXT32 || c == IR_OP_ZEXT32 || c == IR_OP_MOV || c == IR_OP_LOAD || c == IR_OP_STORE;
    if (!narrow_source && c != IR_OP_SETCOND && c != IR_OP_MOVCOND && c != IR_OP_BRCOND && !wide_value(&a[2])) return false;
    if (c == IR_OP_LOAD) {
        Val d = work();
        push(out, with(OP(p->n > 4 ? O_LOAD_RMW : O_LOAD, d, source(&a[2])), 0, 8u << a[3].value / 2));
        if (a[3].value == IR_8S || a[3].value == IR_16S) d = one(out, a[3].value == IR_8S ? O_SEXT8 : O_SEXT16, d);
        assign(out, &a[1], (Pair){ d, a[3].value & 1 ? signs(out, d) : number(0) });
        return true;
    }
    if (c == IR_OP_STORE) {
        push(out, with(OP(O_STORE, NONE, pair(&a[1]).lo, source(&a[2])), 0, (uint32_t)a[3].value));
        return true;
    }
    if (c == IR_OP_SETCOND || c == IR_OP_MOVCOND || c == IR_OP_BRCOND) {
        const int at = c == IR_OP_BRCOND ? 2 : 3;
        if (!wide_value(&a[at]) && !wide_value(&a[at + 1])) return false;
        const Val yes = holds(out, (unsigned)a[1].value, pair(&a[at]), pair(&a[at + 1])), zero = number(0);
        if (c == IR_OP_BRCOND) push(out, with(OP(O_BRCOND, NONE, yes, zero), IR_NE, 0));
        else if (c == IR_OP_SETCOND) assign(out, &a[2], (Pair){ yes, zero });
        else {
            const Pair x = pair(&a[5]), y = pair(&a[6]);
            const Val lo = pick(out, IR_NE, yes, zero, x.lo, y.lo);
            assign(out, &a[2], (Pair){ lo, wide_value(&a[2]) ? pick(out, IR_NE, yes, zero, x.hi, y.hi) : zero });
        }
        return true;
    }
    const Pair x = pair(&a[2]);
    Pair y = p->n > 3 && ir_forms[c].operands[3] == 'v' ? pair(&a[3]) : (Pair){ number(0), number(0) }, r = x;
    switch (c) {
    case IR_OP_MOV:
        break;
    case IR_OP_ADD:
        r = add_pair(out, x, y);
        break;
    case IR_OP_SUB:
        r = subtract_pair(out, x, y);
        break;
    case IR_OP_NEG:
        r = subtract_pair(out, y, x);
        break;
    case IR_OP_MUL:
        r = multiply_pair(out, x, y);
        break;
    case IR_OP_ANDC:
    case IR_OP_ORC:
        if (!wide_value(&a[3])) return false;
        y = (Pair){ one(out, O_NOT, y.lo), one(out, O_NOT, y.hi) };
        r = (Pair){ calc(out, direct[c], x.lo, y.lo), calc(out, direct[c], x.hi, y.hi) };
        break;
    case IR_OP_AND:
    case IR_OP_OR:
    case IR_OP_XOR:
        r = (Pair){ calc(out, direct[c], x.lo, y.lo), calc(out, direct[c], x.hi, y.hi) };
        break;
    case IR_OP_EQV:
        r = (Pair){ one(out, O_NOT, calc(out, O_XOR, x.lo, y.lo)), one(out, O_NOT, calc(out, O_XOR, x.hi, y.hi)) };
        break;
    case IR_OP_NOT:
        r = (Pair){ one(out, O_NOT, x.lo), one(out, O_NOT, x.hi) };
        break;
    case IR_OP_SHL:
    case IR_OP_SHR:
    case IR_OP_SAR:
        r = y.lo.kind == V_CONST ? shift_pair(out, direct[c], x, y.lo.v) : shift_by_value(out, direct[c], x, y.lo);
        break;
    case IR_OP_SEXT8:
    case IR_OP_SEXT16:
        r.lo = one(out, c == IR_OP_SEXT8 ? O_SEXT8 : O_SEXT16, x.lo);
        r.hi = signs(out, r.lo);
        break;
    case IR_OP_SEXT32:
        r.hi = signs(out, x.lo);
        break;
    case IR_OP_ZEXT8:
    case IR_OP_ZEXT16:
        r = (Pair){ calc(out, O_AND, x.lo, number(c == IR_OP_ZEXT8 ? 0xff : 0xffff)), number(0) };
        break;
    case IR_OP_ZEXT32:
    case IR_OP_LO32:
        r.hi = number(0);
        break;
    case IR_OP_HI32:
        r = (Pair){ x.hi, number(0) };
        break;
    case IR_OP_DEPOSIT: {
        const uint64_t mask = field_mask(a[4].value, a[5].value);
        y = shift_pair(out, O_SHL, y, (uint32_t)a[4].value);
        r = (Pair){ merge(out, x.lo, y.lo, (uint32_t)mask), merge(out, x.hi, y.hi, (uint32_t)(mask >> 32)) };
        break;
    }
    case IR_OP_EXTRACT:
    case IR_OP_SEXTRACT:
        r = shift_pair(out, O_SHL, x, (uint32_t)(64 - a[3].value - a[4].value));
        r = shift_pair(out, c == IR_OP_EXTRACT ? O_SHR : O_SAR, r, (uint32_t)(64 - a[4].value));
        break;
    default:
        return false;
    }
    assign(out, &a[1], r);
    return true;
}

static void add_rs(Ops *out, Val d, uint32_t ip)
{
    const Val rs = val(V_TEMP, CALL_TEMPS);
    push(out, with(make(O_GETENV, rs, 0, NULL), 0, FIELD_RS));
    push(out, OP(O_ADD, d, rs, val(V_CONST, ip)));
}

static bool lower_more(Ops *out, const IrOp *p)
{
    const IrArg *a = p->args;
    const IrOpcode c = p->code;
    Val r;
    switch (c) {
    case IR_OP_LO32:
    case IR_OP_HI32:
        if (!wide_value(&a[2])) return false;
        r = c == IR_OP_LO32 ? pair(&a[2]).lo : pair(&a[2]).hi;
        break;
    case IR_OP_SEXT32:
    case IR_OP_ZEXT32:
        r = source(&a[2]);
        break;
    case IR_OP_ROTL:
    case IR_OP_ROTR:
        r = rotate(out, source(&a[2]), source(&a[3]), c == IR_OP_ROTL);
        break;
    case IR_OP_ANDC:
    case IR_OP_ORC:
        r = calc(out, c == IR_OP_ANDC ? O_AND : O_OR, source(&a[2]), one(out, O_NOT, source(&a[3])));
        break;
    case IR_OP_EQV:
        r = one(out, O_NOT, calc(out, O_XOR, source(&a[2]), source(&a[3])));
        break;
    case IR_OP_BSWAP32: {
        const Val x = source(&a[2]), eight = number(8), middle = number(0xff00);
        const Val outer = either(out, calc(out, O_SHR, x, number(24)), calc(out, O_SHL, x, number(24)));
        const Val inner = either(out, calc(out, O_AND, calc(out, O_SHR, x, eight), middle), calc(out, O_SHL, calc(out, O_AND, x, middle), eight));
        r = either(out, outer, inner);
        break;
    }
    case IR_OP_EXTRACT:
    case IR_OP_SEXTRACT: {
        const uint32_t pos = (uint32_t)a[3].value, len = (uint32_t)a[4].value;
        r = calc(out, O_SHL, source(&a[2]), number(32 - pos - len));
        r = calc(out, c == IR_OP_EXTRACT ? O_SHR : O_SAR, r, number(32 - len));
        break;
    }
    case IR_OP_DEPOSIT: {
        const uint32_t mask = (uint32_t)field_mask(a[4].value, a[5].value);
        r = merge(out, source(&a[2]), calc(out, O_SHL, source(&a[3]), number((uint32_t)a[4].value)), mask);
        break;
    }
    case IR_OP_EXTRACT2: {
        const uint32_t pos = (uint32_t)a[4].value;
        const Val lo = source(&a[2]), hi = source(&a[3]);
        r = !pos ? lo : pos == 32 ? hi : either(out, calc(out, O_SHR, lo, number(pos)), calc(out, O_SHL, hi, number(32 - pos)));
        break;
    }
    case IR_OP_CLZ:
    case IR_OP_CTZ:
        r = work();
        push(out, with(OP(O_PURE, r, source(&a[2]), source(&a[3])), 0, (uint32_t)helper_id((Helper){ .code = c })));
        break;
    case IR_OP_PLACE:
        r = work();
        push(out, OP(O_PLACE, r, source(&a[2])));
        break;
    case IR_OP_PEEK:
        r = work();
        push(out, with(OP(O_PEEK, r, source(&a[2]), number((uint32_t)a[3].value)), 0, (uint32_t)a[4].value));
        break;
    case IR_OP_FETCH_TO:
    case IR_OP_FETCH: {
        const Val at = val(V_TEMP, CALL_TEMPS + 1);
        if (full_registers) add_rs(out, at, (uint32_t)a[2].value);
        else push(out, OP(O_ADD, at, val(V_REG, IR_CS_BASE), number((uint32_t)a[2].value)));
        r = work();
        push(out, with(OP(O_LOAD, r, at), 0, 8u << a[3].value / 2));
        if (a[3].value & 1) r = one(out, a[3].value == IR_8S ? O_SEXT8 : O_SEXT16, r);
        if (c == IR_OP_FETCH) break;
        const uint32_t next = (uint32_t)a[2].value + (1u << a[3].value / 2);
        if (full_registers) {
            add_rs(out, at, next);
            r = calc(out, O_ADD, at, r);
        } else r = one(out, O_ZEXT16, calc(out, O_ADD, r, number(next)));
        break;
    }
    case IR_OP_LOAD:
        r = work();
        push(out, with(OP(p->n > 4 ? O_LOAD_RMW : O_LOAD, r, source(&a[2])), 0, 8u << a[3].value / 2));
        if (a[3].value == IR_8S || a[3].value == IR_16S) r = one(out, a[3].value == IR_8S ? O_SEXT8 : O_SEXT16, r);
        break;
    default:
        return false;
    }
    push(out, OP(O_MOV, source(&a[1]), r));
    return true;
}

static void follow_segment(const IrOp *p)
{
    const IrArg *a = p->args;
    const int to = ir_forms[p->code].dest;
    if (p->code == IR_OP_FETCH || p->code == IR_OP_FETCH_TO) reach = IR_CS_BASE - IR_ES_BASE + 1;
    const bool access = p->code == IR_OP_LOAD || p->code == IR_OP_STORE, kept = to >= 0 && a[to].kind == IR_ARG_TEMP;
    int segment = 0;
    for (int i = 0; i < p->n; i++) {
        const int base = segment_of(&a[i]) + 1, owner = i != to && a[i].kind == IR_ARG_TEMP ? behind[a[i].value] : 0;
        if (!base && !owner) continue;
        if (!(access && i == 2) && !(kept && i >= 2 && (p->code == IR_OP_ADD || (p->code == IR_OP_MOV && !base)))) unknown(p);
        segment = owner ? owner : access ? 0 : base;
    }
    if (kept) behind[a[to].value] = access ? 0 : (uint8_t)segment;
    if (!access) return;
    const bool fixed = full_registers && (segment == 1 || segment == 3 || segment == 4);
    if (fixed) flat_segments |= 1u << (segment - 1);
    reach = fixed ? 0 : segment ? (uint8_t)segment : NO_SEGMENT;
}

static void check_segment(Ops *out, const IrOp *p)
{
    if (paged) {
        follow_segment(p);
        return;
    }
    const IrArg *a = p->args;
    const int to = ir_forms[p->code].dest;
    reach = 0;
    if (p->code == IR_OP_LOAD || p->code == IR_OP_STORE) {
        const int segment = a[2].kind == IR_ARG_TEMP ? behind[a[2].value] - 1 : segment_of(&a[2]);
        const unsigned size = p->code == IR_OP_STORE ? (unsigned)a[3].value / 8 : 1u << a[3].value / 2;
        const bool write = p->code == IR_OP_STORE || p->n > 4;
        if (segment < 0) give_up("block %08x reaches memory without a known segment", at_key);
        if (own_stack && segment == STACK) reach = 1 + STACK;
        else if (segment == 0 || segment == 2 || segment == 3) flat_segments |= 1u << segment;
        else {
            const Val t = val(V_TEMP, CALL_TEMPS);
            push(out, OP(O_SUB, t, source(&a[2]), val(V_REG, IR_ES_BASE + (uint32_t)segment)));
            push(out, state(NONE, (Helper){ .code = IR_OP_GETENV, .size = (uint8_t)size, .segment = (uint8_t)segment, .equal = write }, 1, &t));
        }
    }
    if (to < 0) return;
    if (segment_of(&a[to]) >= 0) unknown(p);
    if (a[to].kind != IR_ARG_TEMP) return;
    int segment = 0;
    if (p->code == IR_OP_ADD)
        for (int i = 2; i < 4 && !segment; i++) segment = a[i].kind == IR_ARG_TEMP ? behind[a[i].value] : 1 + segment_of(&a[i]);
    else if (p->code == IR_OP_MOV && a[2].kind == IR_ARG_TEMP) segment = behind[a[2].value];
    behind[a[to].value] = (uint8_t)segment;
}

static bool only_real_mode(const IrOp *p)
{
    const IrOpcode c = p->code;
    return c == IR_OP_LCALL16 || c == IR_OP_NATIVE_INT || c == IR_OP_NATIVE_POPF || c == IR_OP_NATIVE_STI || c == IR_OP_NATIVE_IRET ||
           (c == IR_OP_SETENV && p->args[0].value <= IR_SEL5);
}

static void lower(Ops *out, const IrOp *p, uint32_t ip)
{
    if (segmented) {
        if (only_real_mode(p)) unknown(p);
        if (p->code != IR_OP_REP) check_segment(out, p);
    }
    static const uint8_t plain[IR_OPS] = { [IR_OP_MOV] = O_MOV, [IR_OP_ADD] = O_ADD, [IR_OP_SUB] = O_SUB, [IR_OP_MUL] = O_MUL,
                                           [IR_OP_AND] = O_AND, [IR_OP_OR] = O_OR, [IR_OP_XOR] = O_XOR, [IR_OP_SHL] = O_SHL,
                                           [IR_OP_SHR] = O_SHR, [IR_OP_SAR] = O_SAR, [IR_OP_ZEXT8] = O_ZEXT8, [IR_OP_ZEXT16] = O_ZEXT16,
                                           [IR_OP_SEXT8] = O_SEXT8, [IR_OP_SEXT16] = O_SEXT16, [IR_OP_NOT] = O_NOT, [IR_OP_NEG] = O_NEG };
    const IrArg *a = p->args;
    work_temps = WORK_TEMPS;
    if ((p->code == IR_OP_SETCOND || p->code == IR_OP_MOVCOND || p->code == IR_OP_BRCOND) && (a[1].value == IR_NEVER || a[1].value == IR_ALWAYS)) unknown(p);
    if ((ir_forms[p->code].flags & IR_SIZED) && a[0].value == 64 && p->code != IR_OP_LO32 && p->code != IR_OP_HI32) {
        if (!lower_wide(out, p)) unknown(p);
        return;
    }
    if (p->code == IR_OP_MOV && wide_value(&a[2])) {
        push(out, OP(O_MOV, source(&a[1]), pair(&a[2]).lo));
        return;
    }
    if (plain[p->code]) {
        if (segmented && p->code == IR_OP_ADD && (is_zero(source(&a[2])) || is_zero(source(&a[3]))))
            push(out, OP(O_MOV, source(&a[1]), source(&a[is_zero(source(&a[3])) ? 2 : 3])));
        else if (p->n == 3) push(out, OP(plain[p->code], source(&a[1]), source(&a[2])));
        else push(out, OP(plain[p->code], source(&a[1]), source(&a[2]), source(&a[3])));
        return;
    }
    switch (p->code) {
    case IR_OP_DEPOSIT: {
        const uint64_t at = a[4].value, bits = a[5].value;
        const OpCode code = !at && bits == 16 ? O_DEPOSIT16 : !at && bits == 8 ? O_DEPOSIT8 : at == 8 && bits == 8 ? O_DEPOSIT8_HIGH : O_NONE;
        if (!code) break;
        push(out, OP(code, source(&a[1]), source(&a[2]), source(&a[3])));
        return;
    }
    case IR_OP_EXTRACT:
        if (a[3].value != 8 || a[4].value != 8) break;
        push(out, OP(O_EXTRACT_HIGH, source(&a[1]), source(&a[2])));
        return;
    case IR_OP_SETCOND:
    case IR_OP_MOVCOND:
        if (p->code == IR_OP_SETCOND) push(out, with(OP(O_SETCOND, source(&a[2]), source(&a[3]), source(&a[4])), (unsigned)a[1].value, 0));
        else push(out, with(OP(O_MOVCOND, source(&a[2]), source(&a[3]), source(&a[4]), source(&a[5]), source(&a[6])), (unsigned)a[1].value, 0));
        return;
    case IR_OP_BRCOND:
        push(out, with(OP(O_BRCOND, NONE, source(&a[2]), source(&a[3])), (unsigned)a[1].value, 0));
        return;
    case IR_OP_GETENV:
        if (a[2].value == 8) unknown(p);
        if (a[1].value == IR_IGNORED) {
            push(out, OP(O_MOV, source(&a[0]), val(V_CONST, 0)));
            return;
        }
        push(out, with(make(O_GETENV, a[2].value == 16 ? work() : source(&a[0]), 0, NULL), 0, (uint32_t)a[1].value));
        if (a[2].value == 16) push(out, OP(O_ZEXT16, source(&a[0]), val(V_TEMP, WORK_TEMPS)));
        return;
    case IR_OP_SETENV:
        if (a[0].value == IR_IGNORED) return;
        push(out, with(OP(O_SETENV, NONE, source(&a[1])), 0, (uint32_t)a[0].value));
        return;
    case IR_OP_LOAD:
        if (a[3].value & 1) break;
        push(out, with(OP(p->n > 4 ? O_LOAD_RMW : O_LOAD, source(&a[1]), source(&a[2])), 0, 8u << a[3].value / 2));
        return;
    case IR_OP_STORE:
        push(out, with(OP(O_STORE, NONE, source(&a[1]), source(&a[2])), 0, (uint32_t)a[3].value));
        return;
    case IR_OP_FLAGS_C:
        if (carry_behind(out, a)) return;
    case IR_OP_FLAGS_ALL:
        push(out, with(OP(O_PURE, source(&a[0]), source(&a[1]), source(&a[2]), source(&a[3]), source(&a[4])), 0,
                       (uint32_t)helper_id((Helper){ .code = p->code })));
        return;
    case IR_OP_READ_EFLAGS:
        push(out, state(source(&a[0]), (Helper){ .code = p->code }, 0, NULL));
        return;
    case IR_OP_DIV:
    case IR_OP_IDIV:
        push(out, state(NONE, (Helper){ .code = p->code, .size = (uint8_t)a[0].value }, 1, (Val[]){ source(&a[1]) }));
        return;
    case IR_OP_AAM:
    case IR_OP_AAD:
        push(out, state(NONE, (Helper){ .code = p->code }, 1, (Val[]){ source(&a[0]) }));
        return;
    case IR_OP_AAA:
    case IR_OP_AAS:
    case IR_OP_DAA:
    case IR_OP_DAS:
        push(out, state(NONE, (Helper){ .code = p->code }, 0, NULL));
        return;
    case IR_OP_RCL:
    case IR_OP_RCR:
        if (a[3].kind == IR_ARG_CONST && a[3].value == 1) {
            rotate_carry(out, source(&a[1]), source(&a[2]), 8u << a[0].value, p->code == IR_OP_RCL);
            return;
        }
        push(out, state(source(&a[1]), (Helper){ .code = p->code, .size = (uint8_t)a[0].value }, 2, (Val[]){ source(&a[2]), source(&a[3]) }));
        return;
    case IR_OP_LCALL16:
        far_call(out, p);
        return;
    case IR_OP_LEAVE:
        push(out, make(O_LEAVE, NONE, 0, NULL));
        return;
    case IR_OP_JUMP:
        if (a[0].kind != IR_ARG_MOVING_KEY && !segmented) {
            push(out, OP(O_MOV, val(V_REG, IR_EIP), val(V_CONST, (uint32_t)a[0].value & 0xffff)));
            push(out, make(O_LEAVE, NONE, 0, NULL));
            return;
        }
        push(out, with(make(O_JUMP, NONE, 0, NULL), 0, (uint32_t)a[0].value));
        return;
    case IR_OP_REP:
        if (a[4].value != ip) unknown(p);
        push(out, state(NONE, (Helper){ .code = p->code, .size = (uint8_t)a[1].value, .string = (uint8_t)a[0].value,
                                        .segment = (uint8_t)a[2].value, .equal = (uint8_t)(a[3].value | (a[0].value >> 8 & 1) << 1 | segmented << 2) }, 0, NULL));
        return;
    case IR_OP_NATIVE_INT:
        if (a[1].value != ip || a[2].value != ip + 2) unknown(p);
        push(out, state(NONE, (Helper){ .code = p->code }, 1, (Val[]){ val(V_CONST, ip) }));
        push(out, make(O_LEAVE, NONE, 0, NULL));
        return;
    case IR_OP_NATIVE_POPF:
        if (a[0].value != ip + 1) unknown(p);
        push(out, state(NONE, (Helper){ .code = p->code }, 1, (Val[]){ val(V_CONST, ip + 1) }));
        return;
    case IR_OP_NATIVE_STI:
    case IR_OP_NATIVE_IRET:
        if (a[0].value != ip) unknown(p);
        push(out, state(NONE, (Helper){ .code = p->code }, 0, NULL));
        if (p->code == IR_OP_NATIVE_IRET) push(out, make(O_LEAVE, NONE, 0, NULL));
        return;
    case IR_OP_SYSTEM:
        if (a[0].value == AOT_SYSTEM_ROOM && a[1].value >> 16 == 0 && a[2].value == 0) {
            push(out, state(NONE, (Helper){ .code = p->code, .string = AOT_SYSTEM_ROOM, .size = (uint8_t)(a[1].value >> 8) }, 1, (Val[]){ val(V_CONST, (uint32_t)a[3].value) }));
            return;
        }
        push(out, state(NONE, (Helper){ .code = p->code, .string = (uint8_t)a[0].value }, (a[0].value & 0x7f) < 6 ? 1 : 3,
                        (Val[]){ source(&a[1]), source(&a[2]), val(V_CONST, (uint32_t)a[3].value) }));
        return;
    case IR_OP_PORT_READ:
    case IR_OP_PORT_WRITE:
        push(out, state(NONE, (Helper){ .code = p->code, .size = (uint8_t)a[0].value }, 2, (Val[]){ source(&a[1]), val(V_CONST, (uint32_t)a[2].value) }));
        return;
    case IR_OP_INTERP:
        if (a[0].value != ip) unknown(p);
        push(out, make(O_INTERP, NONE, 0, NULL));
        return;
    default:
        break;
    }
    if (!lower_more(out, p)) unknown(p);
}

static bool may_leave(const Op *o) { return o->code == O_BEGIN || o->code == O_LOAD || o->code == O_LOAD_RMW || o->code == O_STORE || o->code == O_STATE; }
static bool writes(const Op *o, uint32_t reg) { return o->code == O_STATE || (o->d.kind == V_REG && o->d.v == reg); }
static uint32_t below(uint32_t d) { return d ? ALL >> __builtin_clz(d) : 0; }

static uint32_t demand(const Op *o, int i, uint32_t d)
{
    switch (o->code) {
    case O_ADD:
    case O_SUB:
    case O_MUL:
    case O_NEG:
        return below(d);
    case O_MOV:
    case O_NOT:
    case O_OR:
    case O_XOR:
        return d;
    case O_AND:
        return o->s[1 - i].kind == V_CONST ? d & o->s[1 - i].v : d;
    case O_ZEXT16:
        return d & 0xffff;
    case O_ZEXT8:
        return d & 0xff;
    case O_SEXT16:
        return (d & 0xffff) | (d & 0xffff0000 ? 0x8000 : 0);
    case O_SEXT8:
        return (d & 0xff) | (d & 0xffffff00 ? 0x80 : 0);
    case O_SHL:
        return !i && o->s[1].kind == V_CONST ? d >> (o->s[1].v & 31) : ALL;
    case O_SHR:
        return !i && o->s[1].kind == V_CONST ? d << (o->s[1].v & 31) : ALL;
    case O_DEPOSIT16:
        return i ? d & 0xffff : d & 0xffff0000;
    case O_DEPOSIT8:
        return i ? d & 0xff : d & 0xffffff00;
    case O_DEPOSIT8_HIGH:
        return i ? d >> 8 & 0xff : d & 0xffff00ff;
    case O_EXTRACT_HIGH:
        return (d & 0xff) << 8;
    case O_STORE:
        return i || o->aux == 32 ? ALL : (1u << o->aux) - 1;
    case O_LOW:
        return 0xffff;
    case O_STATE: {
        const Helper *h = helper_at((int)o->aux);
        if (!i && (h->code == IR_OP_DIV || h->code == IR_OP_IDIV || h->code == IR_OP_RCL || h->code == IR_OP_RCR))
            return (uint32_t[]){ 0xff, 0xffff, ALL }[h->size];
        return !i && (h->code == IR_OP_PORT_READ || h->code == IR_OP_PORT_WRITE) ? 0xffff : ALL;
    }
    default:
        return ALL;
    }
}

static int flag_slot(uint32_t reg) { return reg == IR_CC_DST ? 0 : reg == IR_CC_SRC ? 1 : reg == IR_CC_SRC2 ? 2 : reg == IR_CC_OP ? 3 : -1; }

static uint32_t flag_mask(int64_t kind, int slot)
{
    static const uint32_t size[] = { 0xff, 0xffff, ALL, ALL };
    if (kind >= 2 && kind <= 45 && (!slot || (slot == 1 && kind >= 6))) return size[(kind - 2) & 3];
    if ((kind == 1 && !slot) || (kind == 49 && slot < 2)) return 0;
    return ALL;
}

typedef enum { READS_ALL, READS_BY_KIND, READS_SOURCE } FlagReads;

static FlagReads flag_reads(const Op *o)
{
    static const uint8_t reads[IR_OPS] = {
        [IR_OP_RCL] = READS_SOURCE, [IR_OP_RCR] = READS_SOURCE, [IR_OP_READ_EFLAGS] = READS_BY_KIND, [IR_OP_DIV] = READS_BY_KIND, [IR_OP_IDIV] = READS_BY_KIND,
        [IR_OP_AAM] = READS_BY_KIND, [IR_OP_AAD] = READS_BY_KIND, [IR_OP_AAA] = READS_BY_KIND, [IR_OP_AAS] = READS_BY_KIND, [IR_OP_DAA] = READS_BY_KIND,
        [IR_OP_DAS] = READS_BY_KIND, [IR_OP_REP] = READS_BY_KIND, [IR_OP_NATIVE_INT] = READS_BY_KIND, [IR_OP_NATIVE_POPF] = READS_BY_KIND,
        [IR_OP_NATIVE_STI] = READS_BY_KIND, [IR_OP_NATIVE_IRET] = READS_BY_KIND, [IR_OP_SYSTEM] = READS_BY_KIND, [IR_OP_PORT_READ] = READS_BY_KIND,
        [IR_OP_PORT_WRITE] = READS_BY_KIND, [IR_OP_GETENV] = READS_BY_KIND,
    };
    return o->code == O_STATE ? reads[helper_at((int)o->aux)->code] : READS_BY_KIND;
}

static uint32_t helper_mask(const Op *o, int64_t kind, int slot)
{
    const FlagReads reads = flag_reads(o);
    return reads == READS_ALL || (reads == READS_SOURCE && slot == flag_slot(IR_CC_SRC)) ? ALL : flag_mask(kind, slot);
}

static void demands(const Flat *f)
{
    if (nkind < f->n) {
        nkind = f->n + 64;
        kind = take((size_t)nkind * sizeof *kind);
    }
    int64_t now = -1;
    uint32_t flags[4];
    memset(need, 0, (size_t)(temps + 1) * sizeof *need);
    for (int i = 0; i < f->n; i++) {
        const Op *o = &f->item[i].op;
        kind[i] = now;
        if (o->d.kind == V_REG && o->d.v == IR_CC_OP) now = o->code == O_MOV && o->s[0].kind == V_CONST ? o->s[0].v : -1;
        if (o->code == O_STATE) now = -1;
    }
    for (int k = 0; k < 4; k++) flags[k] = goes_on ? ALL : flag_mask(now, k);
    for (int i = f->n - 1; i >= 0; i--) {
        const Op *o = &f->item[i].op;
        const int slot = o->d.kind == V_REG ? flag_slot(o->d.v) : -1;
        const uint32_t d = slot >= 0 ? flags[slot] : o->d.kind == V_TEMP ? need[o->d.v] : ALL;
        if (slot >= 0) flags[slot] = 0;
        result[i] = d;
        if (may_leave(o)) for (int k = 0; k < 4; k++) flags[k] |= helper_mask(o, kind[i], k);
        for (int j = 0; j < o->n; j++) {
            uint32_t m = demand(o, j, d);
            if (o->code == O_PURE) {
                const Val by = o->s[3];
                m = flag_mask(by.kind == V_CONST ? by.v : by.kind == V_REG && by.v == IR_CC_OP ? kind[i] : -1, j);
            }
            if (o->s[j].kind == V_TEMP) need[o->s[j].v] |= m;
            else if (o->s[j].kind == V_REG && flag_slot(o->s[j].v) >= 0) flags[flag_slot(o->s[j].v)] |= m;
        }
    }
}

static void add(Flat *f, int part, Op op)
{
    if (f->n == f->room) {
        Placed *more = take((size_t)(f->room * 2 + 256) * sizeof *more);
        if (f->n) memcpy(more, f->item, (size_t)f->n * sizeof *more);
        f->item = more;
        f->room = f->room * 2 + 256;
    }
    f->item[f->n++] = (Placed){ part, op };
}

static void swap(void)
{
    const Flat was = flat;
    flat = spare;
    spare = was;
}

static Val fresh(void)
{
    if (temps + 1 >= room) give_up("block %08x is too large for the direct back end", at_key);
    upper[++temps] = 0;
    return val(V_TEMP, (uint32_t)temps);
}

static uint32_t bits_of(Val a)
{
    return a.kind == V_LOW ? 0xffff : a.kind == V_TEMP ? width[a.v] : ALL;
}

static Val narrowed(Val a, uint32_t m)
{
    if (a.kind == V_CONST && m <= 0xff) a.v = (uint32_t)(int32_t)(int8_t)a.v;
    else if (a.kind == V_CONST && m <= 0xffff) a.v = (uint32_t)(int32_t)(int16_t)a.v;
    return a;
}

static int upper_half(Val a)
{
    if (is_gpr(a)) return (int)a.v;
    return a.kind == V_TEMP && upper[a.v] && upper_age[a.v] == age[upper[a.v] - 1] ? upper[a.v] - 1 : -1;
}

static void name_values(const Ops *part, int nparts)
{
    static int name[NAMES];
    memset(name, 0, sizeof name);
    spare.n = 0;
    for (int p = 0; p < nparts; p++)
        for (int i = 0; i < part[p].n; i++) {
            Op o = part[p].op[i];
            for (int j = 0; j < o.n; j++)
                if (o.s[j].kind == V_TEMP) {
                    if (!name[o.s[j].v]) give_up("block %08x reads t%u before it is written", at_key, o.s[j].v);
                    o.s[j].v = (uint32_t)name[o.s[j].v];
                }
            const int half = !full_registers && (o.code == O_DEPOSIT16 || o.code == O_MOV) ? upper_half(o.s[0]) : -1;
            if (o.code == O_STATE) for (int k = 0; k < GPRS; k++) age[k]++;
            if (o.d.kind == V_TEMP) {
                const Val t = fresh();
                name[o.d.v] = (int)t.v;
                o.d = t;
                if (half >= 0) {
                    if (o.code == O_DEPOSIT16) o.s[0] = val(V_REG, (uint32_t)half);
                    upper[t.v] = half + 1;
                    upper_age[t.v] = age[half];
                }
            } else if (is_gpr(o.d) && !full_registers) {
                const bool insert = (o.code == O_DEPOSIT8 || o.code == O_DEPOSIT8_HIGH) && same(o.d, o.s[0]);
                if (half == (int)o.d.v) o = OP(O_LOW, o.d, o.s[o.code == O_DEPOSIT16]);
                else if (!insert) {
                    age[o.d.v]++;
                    const Val reg = o.d, t = fresh();
                    o.d = t;
                    add(&spare, p, o);
                    o = OP(O_WIDE, reg, t);
                }
            }
            add(&spare, p, o);
        }
    swap();
}

static Op reduced(Op o, uint32_t d)
{
    if (o.code == O_ZEXT16 && is_gpr(o.s[0]) && !full_registers) return OP(O_MOV, o.d, val(V_LOW, o.s[0].v));
    if (o.code != O_AND) for (int j = 0; j < o.n; j++) o.s[j] = narrowed(o.s[j], demand(&o, j, d));
    const uint32_t bits = o.n ? bits_of(o.s[0]) : ALL;
    const bool constant = o.n > 1 && o.s[1].kind == V_CONST;
    bool move = false;
    switch (o.code) {
    case O_ZEXT16:
        move = d <= 0xffff || bits <= 0xffff;
        break;
    case O_SEXT16:
        move = d <= 0xffff;
        break;
    case O_ZEXT8:
        move = d <= 0xff || bits <= 0xff;
        break;
    case O_SEXT8:
        move = d <= 0xff;
        break;
    case O_AND:
        if (!constant) break;
        if ((o.s[1].v & d) == d) move = true;
        else if ((o.s[1].v & d) == (0xffff & d)) return OP(O_ZEXT16, o.d, o.s[0]);
        else if ((o.s[1].v & d) == (0xff & d)) return OP(O_ZEXT8, o.d, o.s[0]);
        break;
    case O_DEPOSIT8:
    case O_DEPOSIT16:
        if (d <= (o.code == O_DEPOSIT16 ? 0xffffu : 0xffu)) return OP(O_MOV, o.d, o.s[1]);
        move = same(o.s[0], o.s[1]);
        break;
    case O_ADD:
    case O_SUB:
    case O_OR:
    case O_XOR:
    case O_SHL:
    case O_SHR:
    case O_SAR:
        move = constant && !o.s[1].v;
        break;
    default:
        break;
    }
    return move ? OP(O_MOV, o.d, o.s[0]) : o;
}

static uint32_t result_bits(const Op *o)
{
    const Val a = o->s[0], b = o->s[1];
    switch (o->code) {
    case O_PEEK:
        return o->aux == IR_8U ? 0xff : o->aux == IR_16U ? 0xffff : ALL;
    case O_LOAD:
    case O_LOAD_RMW:
        return o->aux == 32 ? ALL : (1u << o->aux) - 1;
    case O_ZEXT16:
        return 0xffff;
    case O_ZEXT8:
    case O_EXTRACT_HIGH:
        return 0xff;
    case O_SETCOND:
        return 1;
    case O_MOV:
        return a.kind == V_CONST ? a.v : bits_of(a);
    case O_AND: {
        const uint32_t x = b.kind == V_CONST ? b.v : ALL, y = bits_of(a);
        return below(x < y ? x : y);
    }
    case O_OR:
    case O_XOR: {
        const uint32_t x = bits_of(a), y = b.kind == V_CONST ? b.v : bits_of(b);
        return below(x > y ? x : y);
    }
    case O_SHR:
        return b.kind == V_CONST ? bits_of(a) >> (b.v & 31) : ALL;
    default:
        return ALL;
    }
}

static void reduce(void)
{
    int n = 0;
    demands(&flat);
    for (int i = 0; i < flat.n; i++) {
        const Op *o = &flat.item[i].op;
        if (result[i] || o->d.kind != V_REG || flag_slot(o->d.v) < 0 || may_leave(o)) flat.item[n++] = flat.item[i];
    }
    flat.n = n;
    demands(&flat);
    n = 0;
    for (int i = 0; i < flat.n; i++) {
        const Op o = reduced(flat.item[i].op, result[i]);
        if (o.d.kind == V_TEMP) width[o.d.v] = result_bits(&o);
        if (o.code == O_MOV && same(o.d, o.s[0])) continue;
        flat.item[n++] = (Placed){ flat.item[i].part, o };
    }
    flat.n = n;
}

static bool written_between(uint32_t reg, int from, int to)
{
    for (int i = from + 1; i < to; i++) if (writes(&flat.item[i].op, reg)) return true;
    return false;
}

static void forward_copies(void)
{
    if (nstand < room) {
        nstand = room;
        stand = take((size_t)room * sizeof *stand);
    }
    memset(stand, 0, (size_t)(temps + 1) * sizeof *stand);
    memset(last, -1, (size_t)(temps + 1) * sizeof *last);
    for (int i = 0; i < flat.n; i++)
        for (int j = 0; j < flat.item[i].op.n; j++) if (flat.item[i].op.s[j].kind == V_TEMP) last[flat.item[i].op.s[j].v] = i;
    int n = 0;
    for (int i = 0; i < flat.n; i++) {
        Placed it = flat.item[i];
        for (int j = 0; j < it.op.n; j++)
            if (it.op.s[j].kind == V_TEMP && stand[it.op.s[j].v].kind) it.op.s[j] = stand[it.op.s[j].v];
        if (it.op.code == O_MOV && it.op.d.kind == V_TEMP) {
            const Val from = it.op.s[0];
            if ((from.kind != V_REG && from.kind != V_LOW) || !written_between(from.v, i, last[it.op.d.v])) {
                stand[it.op.d.v] = from;
                continue;
            }
        }
        flat.item[n++] = it;
    }
    flat.n = n;
    memset(last, -1, (size_t)(temps + 1) * sizeof *last);
    for (int i = 0; i < flat.n; i++)
        for (int j = 0; j < flat.item[i].op.n; j++) if (flat.item[i].op.s[j].kind == V_TEMP) last[flat.item[i].op.s[j].v] = i;
    n = 0;
    for (int i = 0; i < flat.n; i++) {
        const Op *o = &flat.item[i].op;
        if (o->d.kind != V_TEMP || last[o->d.v] >= 0 || o->code == O_LOAD || o->code == O_LOAD_RMW || o->code == O_STATE) flat.item[n++] = flat.item[i];
    }
    flat.n = n;
}

static void place_halves(void)
{
    if (full_registers) return;
    demands(&flat);
    spare.n = 0;
    for (int i = 0; i < flat.n; i++) {
        const int part = flat.item[i].part;
        Op o = flat.item[i].op;
        for (int j = 0; j < o.n; j++) {
            const Val x = o.s[j];
            const bool insert = (o.code == O_DEPOSIT8 || o.code == O_DEPOSIT8_HIGH) && same(o.d, o.s[0]);
            if (x.kind == V_LOW) o.s[j].kind = V_REG;
            else if (is_gpr(x) && demand(&o, j, result[i]) > 0xffff && !(insert && !j)) {
                const Val t = fresh();
                add(&spare, part, OP(O_FULL, t, x));
                o.s[j] = t;
            }
        }
        if (o.code == O_LOW) {
            const Val x = o.s[0];
            if (same(x, o.d)) continue;
            int k = 0;
            while (k < spare.n && !(spare.item[k].part == part && spare.item[k].op.code == O_ZEXT16 && same(spare.item[k].op.s[0], x) &&
                                    spare.item[k].op.d.kind == V_TEMP)) k++;
            if (k < spare.n) o = OP(O_MOV, o.d, spare.item[k].op.d);
            else if (x.kind == V_CONST) o = OP(O_MOV, o.d, val(V_CONST, x.v & 0xffff));
            else if (bits_of(x) <= 0xffff || is_gpr(x) || x.kind == V_SELECTOR) o = OP(O_MOV, o.d, x);
        }
        add(&spare, part, o);
    }
    swap();
}

static void coalesce(void)
{
    for (int i = 0; i < flat.n;) {
        const Placed it = flat.item[i];
        int from = -1;
        if (it.op.code == O_MOV && is_fixed(it.op.d) && it.op.s[0].kind == V_TEMP) {
            const Val reg = it.op.d, t = it.op.s[0];
            for (int j = i - 1; j >= 0 && flat.item[j].part == it.part; j--) {
                const Op *q = &flat.item[j].op;
                if (same(q->d, t)) {
                    from = j;
                    break;
                }
                bool uses = false;
                for (int u = 0; u < q->n; u++) uses |= same(q->s[u], reg);
                if (may_leave(q) || same(q->d, reg) || uses) break;
            }
            if (from >= 0 && flat.item[from].op.code != O_LOAD && flat.item[from].op.code != O_LOAD_RMW) {
                int later = -1, written = flat.n;
                for (int k = i + 1; k < flat.n; k++) {
                    const Op *q = &flat.item[k].op;
                    for (int u = 0; u < q->n; u++) if (same(q->s[u], t)) later = k;
                    if (written == flat.n && writes(q, reg.v)) written = k;
                }
                if (later <= written) {
                    flat.item[from].op.d = reg;
                    for (int k = from + 1; k < flat.n; k++)
                        for (int u = 0; u < flat.item[k].op.n; u++) if (same(flat.item[k].op.s[u], t)) flat.item[k].op.s[u] = reg;
                    memmove(&flat.item[i], &flat.item[i + 1], (size_t)(flat.n - i - 1) * sizeof *flat.item);
                    flat.n--;
                    continue;
                }
            }
        }
        i++;
    }
}

static void cross_parts(void)
{
    int ncell = blockcells;
    demands(&flat);
    for (int t = 0; t <= temps; t++) held[t] = cell[t] = copied[t] = -1;
    for (int i = 0; i < flat.n; i++) if (flat.item[i].op.d.kind == V_TEMP) born[flat.item[i].op.d.v] = flat.item[i].part;
    for (int i = 0; i < flat.n; i++) {
        const int part = flat.item[i].part;
        Op *o = &flat.item[i].op;
        for (int j = 0; j < o->n; j++) {
            const Val x = o->s[j];
            if (x.kind != V_TEMP || born[x.v] == part) continue;
            if ((full_registers || demand(o, j, result[i]) <= 0xffff) && held[x.v] >= 0) o->s[j] = val(V_REG, (uint32_t)held[x.v]);
            else {
                if (cell[x.v] < 0) cell[x.v] = ncell++;
                if (ncell > CELLS) give_up("block %08x keeps more than %d values between instructions", at_key, CELLS);
                o->s[j].kind = V_CROSS;
            }
        }
        if (o->d.kind == V_REG) for (int t = 0; t <= temps; t++) if (held[t] == (int)o->d.v) held[t] = -1;
        if (o->code == O_STATE) for (int t = 0; t <= temps; t++) held[t] = -1;
        if ((o->code == O_LOW || o->code == O_MOV) && is_gpr(o->d) && o->s[0].kind == V_TEMP) held[o->s[0].v] = (int)o->d.v;
    }
    if (ncell == blockcells) return;
    spare.n = 0;
    for (int i = 0; i < flat.n; i++) {
        const int part = flat.item[i].part;
        Op o = flat.item[i].op;
        for (int j = 0; j < o.n; j++) {
            if (o.s[j].kind != V_CROSS) continue;
            const uint32_t x = o.s[j].v;
            if (copied[x] != part) {
                const Val t = fresh();
                copied[x] = part;
                copy[x] = (int)t.v;
                add(&spare, part, with(make(O_GETX, t, 0, NULL), 0, (uint32_t)cell[x]));
            }
            o.s[j] = val(V_TEMP, (uint32_t)copy[x]);
        }
        add(&spare, part, o);
        if (o.d.kind == V_TEMP && cell[o.d.v] >= 0) add(&spare, part, with(OP(O_SETX, NONE, o.d), 0, (uint32_t)cell[o.d.v]));
    }
    swap();
}

static void compare(Term *term)
{
    static const uint8_t base[IR_CONDS] = { [IR_LT] = IR_LT, [IR_GE] = IR_LT, [IR_LTU] = IR_LTU, [IR_GEU] = IR_LTU,
                                            [IR_GT] = IR_GT, [IR_LE] = IR_GT, [IR_GTU] = IR_GTU, [IR_LEU] = IR_GTU };
    const Placed it = flat.item[--flat.n];
    static const uint8_t mirrored[IR_CONDS] = { [IR_EQ] = IR_EQ, [IR_NE] = IR_NE, [IR_LT] = IR_GT, [IR_GT] = IR_LT, [IR_GE] = IR_LE,
                                                [IR_LE] = IR_GE, [IR_LTU] = IR_GTU, [IR_GTU] = IR_LTU, [IR_GEU] = IR_LEU, [IR_LEU] = IR_GEU };
    const bool turned = it.op.s[0].kind == V_CONST;
    const Val y = it.op.s[!turned], zero = val(V_CONST, 0);
    Val x = it.op.s[turned];
    int c = turned ? mirrored[it.op.sub] : it.op.sub;
    if (is_zero(y) && (c == IR_LTU || c == IR_GEU)) {
        x = number(c == IR_GEU);
        c = IR_NE;
    }
    if (x.kind == V_CONST) {
        const Val t = fresh();
        add(&flat, it.part, OP(O_MOV, t, x));
        x = t;
    }
    if (is_zero(y) && c == IR_GTU) c = IR_NE;
    if (is_zero(y) && c == IR_LEU) c = IR_EQ;
    term->x = NONE;
    term->y = zero;
    term->cond = c;
    if (is_fixed(x) && (is_fixed(y) || is_zero(y))) {
        term->x = x;
        term->y = y;
    } else if (is_zero(y)) add(&flat, it.part, OP(O_RET, NONE, x));
    else {
        const Val t = fresh();
        if (c == IR_EQ || c == IR_NE) {
            if (y.kind == V_CONST) add(&flat, it.part, OP(O_ADD, t, x, val(V_CONST, -y.v)));
            else add(&flat, it.part, OP(O_SUB, t, x, y));
        } else {
            add(&flat, it.part, with(OP(O_SETCOND, t, x, y), base[c], 0));
            term->cond = base[c] == c ? IR_NE : IR_EQ;
        }
        add(&flat, it.part, OP(O_RET, NONE, t));
    }
}

static bool is_limit(const Op *o) { return o->code == O_STATE && helper_at((int)o->aux)->code == IR_OP_GETENV; }
static bool is_memory(const Op *o) { return o->code == O_LOAD || o->code == O_LOAD_RMW || o->code == O_STORE; }
static bool is_system(const Op *o) { return o->code == O_STATE && helper_at((int)o->aux)->code == IR_OP_SYSTEM; }
static bool is_access(const Op *o) { return is_memory(o) || is_limit(o) || is_system(o); }

static bool reads_flags(const Op *o)
{
    const Val op = val(V_REG, IR_CC_OP);
    if (is_limit(o) || is_system(o)) return false;
    if (o->code == O_STATE) return flag_reads(o) != READS_SOURCE;
    for (int j = 0; j < o->n; j++) if (same(o->s[j], op)) return true;
    return false;
}

static bool sets_flags(const Op *o)
{
    if (o->code != O_STATE) return same(o->d, val(V_REG, IR_CC_OP));
    const IrOpcode c = helper_at((int)o->aux)->code;
    return (c == IR_OP_SYSTEM && (helper_at((int)o->aux)->string & ~AOT_SYSTEM_WIDE) == AOT_SYSTEM_POPF) || c == IR_OP_REP || c == IR_OP_NATIVE_POPF || c == IR_OP_NATIVE_IRET;
}

static bool needs_real_flags(const Ops *insn, const uint32_t *lazy, int from, int n)
{
    for (int i = from; i < n; i++)
        for (int k = 0; k < insn[i].n; k++) {
            const Op *o = &insn[i].op[k];
            if (reads_flags(o) || (!lazy[i] && is_access(o))) return true;
            if (sets_flags(o)) return false;
        }
    return true;
}

static void insert(Ops *list, int at, Op o)
{
    push(list, o);
    memmove(list->op + at + 1, list->op + at, (size_t)(list->n - 1 - at) * sizeof(Op));
    list->op[at] = o;
}

static void insert_before(Ops *insn, int i, Op o)
{
    if (i) push(&insn[i - 1], o);
    else insert(&insn[0], 0, o);
}

static int64_t lazy_flags(Ops *insn, uint32_t *lazy, int n, int64_t real)
{
    const Val op = val(V_REG, IR_CC_OP), kept_op = val(V_TEMP, NAMES - 1);
    int64_t now = real;
    bool away = false;
    for (int i = 0; i < n; i++) {
        bool accesses = false;
        for (int k = 0; k < insn[i].n; k++) accesses |= is_access(&insn[i].op[k]);
        if (!accesses && needs_real_flags(insn, lazy, i, n)) lazy[i] = 0;
    }
    for (int i = 0; i < n; i++) {
        const int count = insn[i].n;
        if (lazy[i]) {
            if (!away && real != lazy[i]) {
                away = true;
                if (real < 0 && needs_real_flags(insn, lazy, i, n)) insert_before(insn, i, OP(O_MOV, kept_op, op));
            }
            if (now != lazy[i]) insert_before(insn, i, OP(O_MOV, op, val(V_CONST, lazy[i])));
            now = lazy[i];
            away = real != now;
        } else if (away && needs_real_flags(insn, lazy, i, n)) {
            insert_before(insn, i, OP(O_MOV, op, real < 0 ? kept_op : val(V_CONST, (uint32_t)real)));
            now = real;
            away = false;
        }
        Ops *at = &insn[i];
        int kept = i ? 0 : at->n - count;
        for (int k = kept; k < at->n; k++) {
            const Op o = at->op[k];
            if (lazy[i]) {
                if (is_access(&o) && now != lazy[i]) give_up("block %08x sets cc_op before an access", at_key);
                if (away && reads_flags(&o)) give_up("block %08x reads cc_op while it is lazy", at_key);
            }
            if (sets_flags(&o)) {
                const bool constant = o.code == O_MOV && o.s[0].kind == V_CONST;
                real = constant ? o.s[0].v : -1;
                away = false;
                if (constant && now == real) continue;
                now = real;
            }
            at->op[kept++] = o;
        }
        at->n = kept;
    }
    if (!away) return real;
    Ops *end = &insn[n - 1];
    const OpCode last = end->n ? end->op[end->n - 1].code : O_MOV;
    insert(end, end->n - (last == O_BRCOND || last == O_LEAVE), OP(O_MOV, op, real < 0 ? kept_op : val(V_CONST, (uint32_t)real)));
    return real;
}

void lower_reset(void)
{
    flat = spare = (Flat){ 0 };
    room = nkind = nstand = 0;
}

static void make_room(int ops)
{
    temps = 0;
    if (room >= 8 * ops + 64) return;
    room = 16 * ops + 256;
    uint32_t **mask[] = { &need, &width };
    int **number[] = { &upper, &upper_age, &last, &born, &held, &cell, &copied, &copy };
    for (size_t i = 0; i < sizeof mask / sizeof *mask; i++) *mask[i] = take((size_t)room * sizeof **mask[i]);
    for (size_t i = 0; i < sizeof number / sizeof *number; i++) *number[i] = take((size_t)room * sizeof **number[i]);
    result = take((size_t)room * sizeof *result);
}

typedef struct {
    Ops *insn;
    uint32_t *ip, *lazy;
    int n, count, label;
    bool marked, ended, alias, settled, reached;
    int64_t flags;
    Term term;
    bool use[NAMES], def[NAMES], live[NAMES];
} Piece;

static Piece *piece;
static int npiece;

static Piece *open_piece(int insns, int label, const Piece *before)
{
    Piece *p = &piece[npiece++];
    p->insn = take((size_t)insns * sizeof *p->insn);
    p->ip = take((size_t)insns * sizeof *p->ip);
    p->lazy = take((size_t)insns * sizeof *p->lazy);
    p->label = label;
    if (before) {
        p->ip[0] = before->ip[before->n - 1];
        p->lazy[0] = before->lazy[before->n - 1];
    }
    p->n = 1;
    return p;
}

static void hold(Op *o)
{
    if (o->d.kind == V_TEMP && o->d.v < HELDS) o->d = val(V_REG, HELD + o->d.v);
    for (int i = 0; i < o->n; i++) if (o->s[i].kind == V_TEMP && o->s[i].v < HELDS) o->s[i] = val(V_REG, HELD + o->s[i].v);
}

static bool goes_away(const IrBlock *in, int i)
{
    while (i + 1 < in->nop && in->op[i].code != IR_OP_LEAVE && in->op[i].code != IR_OP_JUMP) i++;
    return in->op[i].code != IR_OP_JUMP;
}

static void split(const Ir *ir, const IrBlock *in)
{
    int insns = 1, pieces = 1;
    memset(behind, 0, sizeof behind);
    for (int i = 0; i < in->nop; i++) {
        const IrOpcode c = in->op[i].code;
        insns += c == IR_OP_INSN;
        pieces += c == IR_OP_LABEL || c == IR_OP_COUNT || c == IR_OP_BRCOND;
    }
    piece = calloc((size_t)pieces, sizeof *piece);
    if (!piece) give_up("out of memory");
    npiece = 0;
    Piece *p = open_piece(insns, -1, NULL);
    p->ip[0] = ir_offset(ir, in->key);
    p->count = in->kind == IR_CODE ? (int)in->icount : 0;
    for (int i = 0; i < in->nop; i++) {
        const IrOp *o = &in->op[i];
        const bool fresh_piece = !p->marked && !p->insn[0].n && !p->count && !p->ended;
        if (o->code == IR_OP_COVERS || o->code == IR_OP_BUILT) continue;
        if (o->code == IR_OP_LABEL) {
            memset(behind, 0, sizeof behind);
            if (!p->ended) {
                p->ended = true;
                p->term = (Term){ .kind = T_JUMP, .next = { (uint32_t)npiece, true } };
            }
            p = open_piece(insns, (int)o->args[0].value, p);
            continue;
        }
        if (p->ended) unknown(o);
        if (o->code == IR_OP_COUNT) {
            if (!fresh_piece) {
                p->ended = true;
                p->term = (Term){ .kind = T_JUMP, .next = { (uint32_t)npiece, true } };
                p = open_piece(insns, -1, p);
            }
            p->count = (int)o->args[0].value;
        } else if (o->code == IR_OP_INSN) {
            if (p->marked || p->insn[0].n) p->n++;
            p->marked = true;
            p->ip[p->n - 1] = (uint32_t)o->args[0].value;
            p->lazy[p->n - 1] = (uint32_t)o->args[1].value;
        } else if (o->code == IR_OP_BR) {
            p->ended = true;
            p->term = (Term){ .kind = T_JUMP, .next = { (uint32_t)o->args[0].value, true } };
            p->term.taken.inner = true;
        } else {
            Ops *to = &p->insn[p->n - 1];
            const int from = to->n;
            if (qgen_pushes_return(ir, (int)(in - ir->block), i, segment_image)) {
                check_segment(to, o);
                add_rs(to, val(V_TEMP, CALL_TEMPS + 1), (uint32_t)o->args[1].value);
                push(to, with(OP(O_STORE, NONE, val(V_TEMP, CALL_TEMPS + 1), source(&o->args[2])), 0, 32));
            } else if (full_registers && o->code == IR_OP_MOV && o->args[1].kind == IR_ARG_REG && o->args[1].value == IR_EIP && o->args[2].kind == IR_ARG_CONST &&
                       goes_away(in, i)) add_rs(to, val(V_REG, IR_EIP), (uint32_t)o->args[2].value);
            else if (o->code == IR_OP_JUMP && position(ir, (uint32_t)o->args[0].value) < 0) {
                const uint32_t ip = ir_offset(ir, (uint32_t)o->args[0].value);
                if (full_registers) add_rs(to, val(V_REG, IR_EIP), ip);
                else push(to, OP(O_MOV, val(V_REG, IR_EIP), number(ip)));
                push(to, make(O_LEAVE, NONE, 0, NULL));
            } else lower(to, o, p->ip[p->n - 1]);
            for (int k = from; tight && k < to->n; k++) hold(&to->op[k]);
            for (int k = from; segmented && k < to->n; k++) if (is_memory(&to->op[k])) to->op[k].sub = reach;
            const Op *last_op = to->n ? &to->op[to->n - 1] : NULL;
            if (o->code == IR_OP_BRCOND) {
                p->ended = true;
                p->term = (Term){ .kind = T_BRANCH, .taken = { (uint32_t)o->args[4].value, true }, .next = { (uint32_t)npiece, true } };
                p = open_piece(insns, -1, p);
            } else if (last_op && last_op->code == O_JUMP) {
                p->ended = true;
                p->term = (Term){ .kind = T_JUMP, .next = { last_op->aux, false } };
                to->n--;
            } else if (last_op && last_op->code == O_LEAVE) {
                p->ended = true;
                p->term = (Term){ .kind = T_LEAVE };
            } else if (last_op && last_op->code == O_INTERP) {
                p->ended = true;
                p->term = (Term){ .kind = T_INTERP };
                to->n--;
            }
        }
    }
    if (!p->ended) give_up("block %08x has no end", at_key);
}

static uint32_t labelled(uint32_t label, int from)
{
    for (int i = from + 1; i < npiece; i++) if (piece[i].label == (int)label) return (uint32_t)i;
    give_up("block %08x jumps back inside or to a missing label", at_key);
}

static void resolve(void)
{
    for (int i = npiece - 1; i >= 0; i--) {
        Piece *p = &piece[i];
        if (p->term.kind == T_BRANCH || p->term.taken.inner) {
            Target *t = p->term.kind == T_BRANCH ? &p->term.taken : &p->term.next;
            t->to = labelled(t->to, i);
        }
        p->term.taken.inner &= p->term.kind == T_BRANCH;
        Target *end[] = { &p->term.taken, &p->term.next };
        if (p->term.kind == T_JUMP && !p->term.next.inner && !tight)
            for (int k = 0; k < p->n; k++) {
                int kept = 0;
                for (int j = 0; j < p->insn[k].n; j++) {
                    const Op o = p->insn[k].op[j];
                    if (o.d.kind != V_REG || o.d.v != IR_EIP) p->insn[k].op[kept++] = o;
                    else if (o.code != O_MOV || o.s[0].kind != V_CONST || o.s[0].v != (p->term.next.to & (full_registers ? IR_FLAT32_OFFSET : 0xffff)))
                        give_up("block %08x jumps to %08x with another address in eip", at_key, p->term.next.to);
                }
                p->insn[k].n = kept;
            }
        for (int k = 0; k < 2; k++)
            if (end[k]->inner && piece[end[k]->to].alias) *end[k] = piece[end[k]->to].term.next;
        p->alias = i && !p->marked && !p->count && !p->insn[0].n && p->term.kind == T_JUMP;
    }
}

static void find_live(void)
{
    static int cells[NAMES], until[CELLS];
    memset(cells, -1, sizeof cells);
    memset(until, -1, sizeof until);
    blockcells = 0;
    for (int i = npiece - 1; i >= 0; i--) {
        Piece *p = &piece[i];
        for (int k = 0; k < p->n; k++)
            for (int j = 0; j < p->insn[k].n; j++) {
                const Op *o = &p->insn[k].op[j];
                for (int u = 0; u < o->n; u++) if (o->s[u].kind == V_TEMP && !p->def[o->s[u].v]) p->use[o->s[u].v] = true;
                if (o->d.kind == V_TEMP) p->def[o->d.v] = true;
            }
        const Target end[] = { p->term.taken, p->term.next };
        for (int k = 0; k < 2; k++)
            if (end[k].inner) for (int t = 0; t < NAMES; t++) p->live[t] |= piece[end[k].to].use[t];
        for (int t = 0; t < NAMES; t++) p->use[t] |= p->live[t] && !p->def[t];
    }
    for (int t = 0; t < NAMES; t++) if (piece[0].use[t]) give_up("block %08x reads t%d before it is written", at_key, t);
    for (int i = 0; i < npiece; i++)
        for (int t = 0; t < NAMES; t++) {
            if (!piece[i].live[t] || cells[t] >= 0) continue;
            int to = i, c = 0;
            for (int j = i; j < npiece; j++) if (piece[j].live[t] || piece[j].use[t]) to = j;
            while (c < CELLS && until[c] >= i) c++;
            if (c == CELLS) give_up("block %08x keeps more than %d values between its parts", at_key, CELLS);
            until[c] = to;
            cells[t] = c;
            if (c >= blockcells) blockcells = c + 1;
        }
    for (int i = 0; i < npiece; i++) {
        Piece *p = &piece[i];
        bool written[NAMES] = { 0 };
        for (int k = 0; k < p->n; k++) {
            Ops now = { 0 };
            bool loaded[NAMES] = { 0 };
            for (int j = 0; j < p->insn[k].n; j++) {
                const Op o = p->insn[k].op[j];
                if (o.code == O_SPLIT) memset(loaded, 0, sizeof loaded);
                for (int u = 0; u < o.n; u++) {
                    const Val t = o.s[u];
                    if (t.kind != V_TEMP || written[t.v] || loaded[t.v]) continue;
                    loaded[t.v] = true;
                    push(&now, with(make(O_GETX, t, 0, NULL), 0, (uint32_t)cells[t.v]));
                }
                push(&now, o);
                if (o.d.kind != V_TEMP) continue;
                written[o.d.v] = true;
                if (p->live[o.d.v]) push(&now, with(OP(O_SETX, NONE, o.d), 0, (uint32_t)cells[o.d.v]));
            }
            ops_recycle(&p->insn[k]);
            p->insn[k] = now;
        }
    }
}

static void settle_flags(Piece *p)
{
    const int64_t real = lazy_flags(p->insn, p->lazy, p->n, p->reached ? p->flags : -1);
    const Target end[] = { p->term.taken, p->term.next };
    for (int k = 0; k < 2; k++) {
        if (!end[k].inner) continue;
        Piece *to = &piece[end[k].to];
        to->flags = to->reached && to->flags != real ? -1 : real;
        to->reached = true;
    }
    p->settled = true;
}

static bool break_up(Piece *p, const Block *b)
{
    bool broken = false;
    for (int i = b->npart - 1; i >= 0; i--) {
        const Shape s = canonical(&b->part[i]);
        const Code code = generate(s.op, s.n, NULL, 0, false, false);
        if (!code.why) continue;
        Ops *insn = &p->insn[b->own[i]], now = { 0 };
        int part = 0, from = 0, to;
        for (int k = i; k && b->own[k - 1] == b->own[i]; k--) part++;
        for (; part; from++) part -= insn->op[from].code == O_SPLIT;
        for (to = from; to < insn->n && insn->op[to].code != O_SPLIT; to++) continue;
        if (to - from < 2) give_up("block %08x: %s", at_key, code.why);
        for (int k = 0; k < insn->n; k++) {
            if (k == (from + to) / 2) push(&now, make(O_SPLIT, NONE, 0, NULL));
            push(&now, insn->op[k]);
        }
        ops_recycle(insn);
        *insn = now;
        broken = true;
    }
    return broken;
}

static void test_start(const IrBlock *in, Ops *insn)
{
    const uint32_t bytes = in->next - in->key;
    const Val at = number(in->key & 0xfff), end = number(bytes > 0xff0 ? 0 : -(bytes + 15));
    insert(insn, 0, make(O_SPLIT, NONE, 0, NULL));
    insert(insn, 0, with(OP(O_BEGIN, NONE, at, end), 0, full_registers ? AT_RS : AT_CS_BASE));
}

static bool lower_piece(const IrBlock *in, Piece *p, Block *out)
{
    const int n = p->n;
    bool leaves = false;
    *out = (Block){ .ir = in, .inner = p != piece, .count = p->count, .nip = n, .ip = p->ip, .term = p->term };
    for (int k = 0; k < p->insn[0].n; k++) leaves |= may_leave(&p->insn[0].op[k]);
    if (!p->marked && p->label >= 0 && leaves) give_up("block %08x may fault behind a label without an address", at_key);
    if (!p->marked && !leaves) p->lazy[0] = 0;
    if (p->count && p->count != n) give_up("block %08x counts its instructions wrongly", at_key);
    if (!p->settled) {
        settle_flags(p);
        if (paged && p == piece && in->kind == IR_CODE) test_start(in, &p->insn[0]);
    }
    int ops = 0, nparts = n;
    for (int i = 0; i < n; i++)
        for (int k = 0; k < p->insn[i].n; k++, ops++) nparts += p->insn[i].op[k].code == O_SPLIT;
    out->part = take((size_t)nparts * sizeof *out->part);
    out->own = take((size_t)nparts * sizeof *out->own);
    for (int i = 0; i < n; i++) {
        out->own[out->npart++] = i;
        for (int k = 0; k < p->insn[i].n; k++) {
            if (p->insn[i].op[k].code == O_SPLIT) out->own[out->npart++] = i;
            else push(&out->part[out->npart - 1], p->insn[i].op[k]);
        }
    }
    goes_on = p->term.taken.inner || p->term.next.inner;
    make_room(ops);
    name_values(out->part, out->npart);
    for (int i = 0; i < 5; i++) {
        reduce();
        forward_copies();
    }
    place_halves();
    if (flat.n && flat.item[flat.n - 1].op.code == O_BRCOND) compare(&out->term);
    cross_parts();
    coalesce();
    for (int i = 0; i < out->npart; i++) {
        out->part[i].n = 0;
        if (tight) push(&out->part[i], make(O_KEEP, NONE, 0, NULL));
    }
    for (int i = 0; i < flat.n; i++) push(&out->part[flat.item[i].part], flat.item[i].op);
    return !break_up(p, out);
}

int lower_block(const Ir *ir, const IrBlock *in, Block **out)
{
    at_key = in->key;
    tight = !ir->segments && in->key == IR_BUILT;
    split(ir, in);
    resolve();
    find_live();
    int *place = take((size_t)npiece * sizeof *place), n = 0;
    for (int i = 0; i < npiece; i++) if (!piece[i].alias) place[i] = n++;
    *out = take((size_t)n * sizeof **out);
    for (int i = 0; i < npiece; i++) {
        if (piece[i].alias) continue;
        Block *b = &(*out)[place[i]];
        while (!lower_piece(in, &piece[i], b)) continue;
        if (b->term.taken.inner) b->term.taken.to = (uint32_t)place[b->term.taken.to];
        if (b->term.next.inner) b->term.next.to = (uint32_t)place[b->term.next.to];
    }
    for (int i = 0; i < npiece; i++) for (int k = 0; k < piece[i].n; k++) ops_recycle(&piece[i].insn[k]);
    free(piece);
    return n;
}
