#include <setjmp.h>
#include <string.h>
#include "direct-internal.h"

enum { MAX_TEMPS = 128, MAX_LINES = 512, GROUP_LEAST = 3, GROUP_MOST = 32, GROUP_BYTES = 256 };

static const uint8_t pool[] = { 10, 11, 12, 13, 15 };
enum { POOL = 1 << 10 | 1 << 11 | 1 << 12 | 1 << 13 | 1 << 15 };

typedef struct {
    int from, to, offset;
    uint8_t reg, bits;
    bool load;
} Access;

typedef struct {
    int first, last, low, bytes, begin, end;
    bool store;
} AccessGroup;

typedef struct {
    uint32_t root;
    int32_t offset;
} AddrExpr;

typedef struct {
    const Op *op;
    const uint8_t *param;
    int n, at, labels, lines;
    bool body, fast;
    uint32_t free, pool;
    uint8_t home[MAX_TEMPS], hint[MAX_TEMPS];
    int last[MAX_TEMPS];
    int scratch[16], nscratch;
    int offset[MAX_PARAMS], data;
    AddrExpr temp[MAX_TEMPS], own[IR_REGS + 2];
    uint32_t roots;
    Access access[GROUP_MOST];
    int naccess;
    AccessGroup group;
    bool grouped;
} State;

static State g;
static Rv out[MAX_LINES];
static jmp_buf stop;
static const char *stopped;

static _Noreturn void cannot(const char *why)
{
    stopped = why;
    _longjmp(stop, 1);
}

static void put(RvCode code, int a, int b, int c, int32_t imm)
{
    if (code == R_MV && a == b) return;
    if (g.lines == MAX_LINES) cannot("an instruction is too long");
    out[g.lines++] = (Rv){ (uint8_t)code, (uint8_t)a, (uint8_t)b, (uint8_t)c, imm };
}

static bool is_free(int reg) { return g.free >> reg & 1; }
static void give(int reg) { g.free |= (1u << reg) & g.pool; }

static int grab(int want, int avoid)
{
    if (want && is_free(want)) {
        g.free &= ~(1u << want);
        return want;
    }
    for (int i = sizeof pool - 1; i >= 0; i--)
        if (is_free(pool[i]) && pool[i] != avoid) {
            g.free &= ~(1u << pool[i]);
            return pool[i];
        }
    cannot("an instruction needs more registers than there are");
}

static void scratch(int reg)
{
    if (g.nscratch == sizeof g.scratch / sizeof *g.scratch) cannot("an instruction needs more registers than there are");
    g.scratch[g.nscratch++] = reg;
}

static bool in_scratch(int reg)
{
    for (int i = 0; i < g.nscratch; i++) if (g.scratch[i] == reg) return true;
    return false;
}

static void unscratch(int reg)
{
    for (int i = 0; i < g.nscratch; i++)
        if (g.scratch[i] == reg) {
            memmove(&g.scratch[i], &g.scratch[i + 1], (size_t)(--g.nscratch - i) * sizeof *g.scratch);
            return;
        }
}

static int temporary(void)
{
    const int reg = grab(0, 0);
    scratch(reg);
    return reg;
}

static void rebase(int reg, bool paragraph)
{
    const int x = temporary();
    put(R_LW, x, REG_S0, 0, AT_RS);
    put(R_ADD, reg, reg, x, 0);
    put(R_AND, reg, reg, REG_A4, 0);
    if (paragraph) put(R_SLLI, reg, reg, 0, 4);
}

static void constant(Val a, int reg)
{
    if (a.kind == V_CONST) put(R_LI, reg, 0, 0, (int32_t)a.v);
    else if (a.kind == V_SELECTOR || a.kind == V_PARAGRAPH) {
        put(R_LI, reg, 0, 0, (int32_t)(a.kind == V_SELECTOR ? a.v : a.v >> 4));
        rebase(reg, a.kind == V_PARAGRAPH);
    } else if (a.kind == V_PARAM) {
        const int at = g.offset[a.v];
        if (a.param == P_SIGNED) put(R_LH, reg, REG_RA, 0, at);
        else if (a.param == P_UNSIGNED) put(R_LHU, reg, REG_RA, 0, at);
        else if (a.param == P_BYTE) put(R_LB, reg, REG_RA, 0, at);
        else if (a.param == P_WORD) {
            const int x = temporary();
            put(R_LHU, x, REG_RA, 0, at + 2);
            put(R_SLLI, x, x, 0, 16);
            put(R_LHU, reg, REG_RA, 0, at);
            put(R_OR, reg, reg, x, 0);
        } else {
            put(R_LHU, reg, REG_RA, 0, at);
            rebase(reg, a.param == P_PARAGRAPH);
        }
    } else cannot("an operand has no value");
}

static int reg_of(Val a)
{
    if (a.kind == V_TEMP) return g.home[a.v];
    if (is_fixed(a)) return fixed_register(a.v);
    if (is_zero(a)) return REG_ZERO;
    const int reg = temporary();
    if (a.kind == V_REG) put(R_LW, reg, REG_S0, 0, state_offset(a.v));
    else constant(a, reg);
    return reg;
}

static void load_into(int reg, Val a)
{
    if (a.kind == V_TEMP || is_fixed(a)) put(R_MV, reg, reg_of(a), 0, 0);
    else if (a.kind == V_REG) put(R_LW, reg, REG_S0, 0, state_offset(a.v));
    else constant(a, reg);
}

static bool dies(Val a)
{
    if (a.kind != V_TEMP || g.last[a.v] > g.at) return false;
    int uses = 0;
    for (int j = 0; j < g.op[g.at].n; j++) uses += same(g.op[g.at].s[j], a);
    return uses == 1;
}

static int target(Val d, int n, const Val *from)
{
    if (d.kind == V_REG) return is_fixed(d) ? fixed_register(d.v) : temporary();
    for (int i = 0; i < n; i++)
        if (dies(from[i]) && g.home[from[i].v]) {
            const int reg = g.home[from[i].v];
            g.home[from[i].v] = 0;
            return g.home[d.v] = (uint8_t)reg;
        }
    return g.home[d.v] = (uint8_t)grab(g.hint[d.v], 0);
}

static void finish(Val d, int reg)
{
    if (d.kind == V_REG && !is_fixed(d)) put(R_SW, reg, REG_S0, 0, state_offset(d.v));
}

static int resident(int reg)
{
    for (int t = 0; t < MAX_TEMPS; t++) if (g.home[t] == reg) return t;
    return -1;
}

static void evict(int reg)
{
    if (is_free(reg)) {
        g.free &= ~(1u << reg);
        return;
    }
    const int t = resident(reg);
    if (t < 0) cannot("a register is needed twice");
    const int to = grab(0, reg);
    put(R_MV, to, reg, 0, 0);
    g.home[t] = (uint8_t)to;
}

static void move_to(int reg, Val a)
{
    if (a.kind == V_TEMP && g.home[a.v] == reg) {
        if (g.last[a.v] <= g.at) g.home[a.v] = 0;
        else {
            const int to = grab(0, reg);
            put(R_MV, to, reg, 0, 0);
            g.home[a.v] = (uint8_t)to;
        }
        scratch(reg);
        return;
    }
    evict(reg);
    scratch(reg);
    load_into(reg, a);
}

static void call(int symbol)
{
    if (g.body) put(R_LINK_T0, 0, 0, 0, symbol);
    else put(R_LINK_RA, 0, 0, 0, symbol | SYM_KEEP_RA);
}

static void set_condition(int c, int d, Val x, Val y)
{
    static const uint8_t opposite[IR_CONDS] = { [IR_GEU] = IR_LTU, [IR_GE] = IR_LT, [IR_LEU] = IR_GTU, [IR_LE] = IR_GT };
    const int base = opposite[c] ? opposite[c] : c;
    if (base == IR_EQ || base == IR_NE) {
        int reg = reg_of(x);
        if (!is_zero(y)) {
            if (y.kind == V_CONST && fits((int32_t)-y.v, 12)) put(R_ADDI, d, reg, 0, (int32_t)-y.v);
            else put(R_SUB, d, reg, reg_of(y), 0);
            reg = d;
        }
        if (base == IR_EQ) put(R_SLTIU, d, reg, 0, 1);
        else put(R_SLTU, d, REG_ZERO, reg, 0);
        return;
    }
    const bool unsign = base == IR_LTU || base == IR_GTU, less = base == IR_LT || base == IR_LTU;
    if (less && y.kind == V_CONST && fits((int32_t)y.v, 12)) put(unsign ? R_SLTIU : R_SLTI, d, reg_of(x), 0, (int32_t)y.v);
    else {
        const int a = reg_of(x), b = reg_of(y);
        put(unsign ? R_SLTU : R_SLT, d, less ? a : b, less ? b : a, 0);
    }
    if (opposite[c]) put(R_XORI, d, d, 0, 1);
}

static bool compact(int reg) { return reg >= 8 && reg <= 15; }

static void invert(int d, int a)
{
    if (d == a && compact(d)) put(R_NOT, d, 0, 0, 0);
    else put(R_XORI, d, a, 0, -1);
}

static void arithmetic(const Op *o)
{
    static const uint8_t code[] = { [O_ADD] = R_ADD, [O_SUB] = R_SUB, [O_MUL] = R_MUL, [O_MULHU] = R_MULHU, [O_AND] = R_AND, [O_OR] = R_OR, [O_XOR] = R_XOR };
    static const uint8_t immediate[] = { [O_AND] = R_ANDI, [O_OR] = R_ORI, [O_XOR] = R_XORI };
    const Val d = o->d;
    Val from[] = { o->s[0], o->s[1] };
    if (from[0].kind != V_REG && from[0].kind != V_TEMP && o->code != O_SUB) {
        from[0] = o->s[1];
        from[1] = o->s[0];
    }
    const bool is_constant = from[1].kind == V_CONST;
    const int32_t v = (int32_t)(o->code == O_SUB ? -from[1].v : from[1].v);
    int r;
    if (is_constant && fits(v, 12) && o->code != O_MUL && o->code != O_MULHU) {
        const int a = reg_of(from[0]);
        r = target(d, 1, from);
        if (o->code == O_XOR && v == -1) invert(r, a);
        else put(o->code == O_ADD || o->code == O_SUB ? R_ADDI : immediate[o->code], r, a, 0, v);
    } else if (is_constant && o->code == O_ADD && v >= -4096 && v <= 4094) {
        const int a = reg_of(from[0]), half = v >> 1;
        r = target(d, 1, from);
        put(R_ADDI, r, a, 0, half);
        put(R_ADDI, r, r, 0, v - half);
    } else {
        const int a = reg_of(from[0]), b = reg_of(from[1]);
        r = target(d, o->code == O_SUB ? 1 : 2, from);
        if (r != a && r != b && d.kind == V_TEMP && (in_scratch(a) || in_scratch(b))) {
            const int q = in_scratch(a) ? a : b;
            give(r);
            unscratch(q);
            g.home[d.v] = (uint8_t)q;
            r = q;
        }
        const bool turned = r == b && o->code != O_SUB;
        put(code[o->code], r, turned ? b : a, turned ? a : b, 0);
    }
    finish(d, r);
}

static void shift(const Op *o)
{
    static const uint8_t by_reg[] = { [O_SHL] = R_SLL, [O_SHR] = R_SRL, [O_SAR] = R_SRA }, by_value[] = { [O_SHL] = R_SLLI, [O_SHR] = R_SRLI, [O_SAR] = R_SRAI };
    const int a = reg_of(o->s[0]);
    if (o->s[1].kind == V_CONST) {
        const int r = target(o->d, 1, o->s);
        put(by_value[o->code], r, a, 0, (int32_t)(o->s[1].v & 31));
        finish(o->d, r);
        return;
    }
    const int b = reg_of(o->s[1]), r = target(o->d, 1, o->s);
    put(by_reg[o->code], r, a, b, 0);
    finish(o->d, r);
}

static void unary(const Op *o)
{
    const int a = reg_of(o->s[0]), r = target(o->d, 1, o->s);
    switch (o->code) {
    case O_ZEXT16:
        put(R_AND, r, a, REG_A4, 0);
        break;
    case O_ZEXT8:
        put(R_ANDI, r, a, 0, 255);
        break;
    case O_SEXT16:
    case O_SEXT8:
        put(R_SLLI, r, a, 0, o->code == O_SEXT16 ? 16 : 24);
        put(R_SRAI, r, r, 0, o->code == O_SEXT16 ? 16 : 24);
        break;
    case O_NOT:
        invert(r, a);
        break;
    case O_NEG:
        put(R_SUB, r, REG_ZERO, a, 0);
        break;
    default:
        put(R_SRLI, r, a, 0, 8);
        put(R_ANDI, r, r, 0, 255);
        break;
    }
    finish(o->d, r);
}

static void deposit(const Op *o)
{
    bool high = o->code == O_DEPOSIT8_HIGH;
    const bool zero = is_zero(o->s[1]);
    Val b = o->s[1];
    const int a = reg_of(o->s[0]);
    int from, t;
    if (high && b.kind == V_CONST) {
        b.v = (b.v & 255) << 8;
        high = false;
    }
    if (b.kind == V_TEMP && dies(b)) from = t = g.home[b.v];
    else if (b.kind == V_TEMP || b.kind == V_REG) {
        from = reg_of(b);
        t = in_scratch(from) ? from : temporary();
    } else from = t = zero ? REG_ZERO : reg_of(b);
    if (t == REG_ZERO) t = temporary();
    if (high) {
        put(R_SLLI, t, from, 0, 8);
        from = t;
    }
    if (from == REG_ZERO) put(R_MV, t, a, 0, 0);
    else put(R_XOR, t, from, a, 0);
    if (o->code == O_DEPOSIT8) put(R_ANDI, t, t, 0, 255);
    else if (o->code == O_DEPOSIT16) put(R_AND, t, t, REG_A4, 0);
    else {
        put(R_AND, t, t, REG_A4, 0);
        put(R_SRLI, t, t, 0, 8);
        put(R_SLLI, t, t, 0, 8);
    }
    const int r = target(o->d, 1, o->s);
    put(R_XOR, r, a, t, 0);
    finish(o->d, r);
}

static void place(Val d, int reg)
{
    if (d.kind == V_TEMP) {
        unscratch(reg);
        g.home[d.v] = (uint8_t)reg;
    } else if (is_fixed(d)) put(R_MV, fixed_register(d.v), reg, 0, 0);
    else finish(d, reg);
}

static void choose(const Op *o)
{
    static const struct { uint8_t code, swap; } skip[IR_CONDS] = {
        [IR_EQ] = { R_BNE, 0 }, [IR_NE] = { R_BEQ, 0 }, [IR_LTU] = { R_BGEU, 0 }, [IR_GEU] = { R_BLTU, 0 }, [IR_LT] = { R_BGE, 0 },
        [IR_GE] = { R_BLT, 0 }, [IR_GTU] = { R_BGEU, 1 }, [IR_LEU] = { R_BLTU, 1 }, [IR_GT] = { R_BGE, 1 }, [IR_LE] = { R_BLT, 1 } };
    const Val d = o->d, *s = o->s;
    int x = reg_of(s[0]), y = reg_of(s[1]);
    if (skip[o->sub].swap) {
        const int was = x;
        x = y;
        y = was;
    }
    const int r = is_fixed(d) ? fixed_register(d.v) : temporary();
    const bool keep = same(d, s[3]), direct = keep || (!same(d, s[0]) && !same(d, s[1]) && !same(d, s[2]) && r != x && r != y);
    const int t = direct ? r : temporary();
    if (!keep) {
        if (s[3].kind == V_TEMP || s[3].kind == V_REG) put(R_MV, t, reg_of(s[3]), 0, 0);
        else constant(s[3], t);
    }
    const int label = ++g.labels, code = skip[o->sub].code;
    if (y == REG_ZERO && (code == R_BNE || code == R_BEQ)) put(code == R_BNE ? R_BNEZ : R_BEQZ, x, 0, 0, label);
    else put(code, x, y, 0, label);
    load_into(t, s[2]);
    put(R_LABEL, 0, 0, 0, label);
    put(R_MV, r, t, 0, 0);
    if (d.kind == V_TEMP) place(d, r);
    else finish(d, r);
}

static AddrExpr *addr_slot(Val a)
{
    return a.kind == V_TEMP ? &g.temp[a.v] : (a.kind == V_REG || a.kind == V_LOW) && a.v < IR_REGS + 2 ? &g.own[a.v] : NULL;
}

static AddrExpr addr_expr_of(Val a)
{
    AddrExpr *const p = addr_slot(a);
    if (!p) return (AddrExpr){ .root = ++g.roots };
    if (!p->root) *p = (AddrExpr){ .root = ++g.roots };
    return *p;
}

static void track_address(const Op *o)
{
    AddrExpr *const d = addr_slot(o->d);
    if (!d) return;
    const bool add = o->code == O_ADD, sub = o->code == O_SUB, turned = add && o->s[0].kind == V_CONST;
    const Val by = o->s[!turned];
    if (o->code == O_MOV && o->d.kind != V_LOW && o->s[0].kind != V_LOW) *d = addr_expr_of(o->s[0]);
    else if ((add || sub) && by.kind == V_CONST && o->d.kind != V_LOW && o->s[turned].kind != V_LOW) {
        const AddrExpr from = addr_expr_of(o->s[turned]);
        *d = (AddrExpr){ from.root, (int32_t)((uint32_t)from.offset + (sub ? 0u - by.v : by.v)) };
    } else *d = (AddrExpr){ .root = ++g.roots };
}

static bool is_access(const Op *o) { return o->code == O_LOAD || o->code == O_LOAD_RMW || o->code == O_STORE; }

static bool is_groupable(const Op *o) { return (o->code >= O_MOV && o->code <= O_SETCOND) || (o->code >= O_GETENV && o->code <= O_SETENV) || o->code == O_GETX || o->code == O_SETX || is_access(o); }

static bool find_group(void)
{
    if (!full_registers || !g.body || !is_access(&g.op[g.at]) || (g.op[g.at].sub && g.op[g.at].sub != 1 + STACK)) return false;
    AddrExpr temp[MAX_TEMPS], own[IR_REGS + 2];
    const uint32_t roots = g.roots;
    memcpy(temp, g.temp, sizeof temp);
    memcpy(own, g.own, sizeof own);
    const AddrExpr first = addr_expr_of(g.op[g.at].s[g.op[g.at].code == O_STORE]);
    int low = first.offset, high = low, n = 0;
    AccessGroup found = { .first = g.at, .last = g.at };
    for (int i = g.at; i < g.n && is_groupable(&g.op[i]); i++) {
        const Op *o = &g.op[i];
        if (is_access(o)) {
            const AddrExpr p = addr_expr_of(o->s[o->code == O_STORE]);
            const int end = p.offset + (int)o->aux / 8;
            if (o->sub != g.op[g.at].sub || p.root != first.root || n == GROUP_MOST || (end > high ? end : high) - (p.offset < low ? p.offset : low) > GROUP_BYTES) break;
            if (p.offset < low) low = p.offset;
            if (end > high) high = end;
            found.store |= o->code != O_LOAD;
            found.last = i;
            n++;
        }
        track_address(o);
    }
    memcpy(g.temp, temp, sizeof temp);
    memcpy(g.own, own, sizeof own);
    g.roots = roots;
    found.low = low;
    found.bytes = high - low;
    g.group = found;
    return n >= GROUP_LEAST;
}

static int base_register(uint32_t root, int32_t *offset)
{
    for (int i = 0; i < IR_REGS + 2; i++)
        if (g.own[i].root == root && is_fixed(val(V_REG, (uint32_t)i))) return *offset = g.own[i].offset, fixed_register((uint32_t)i);
    for (int t = 0; t < MAX_TEMPS; t++)
        if (g.temp[t].root == root && g.home[t] && g.home[t] != REG_A0) return *offset = g.temp[t].offset, g.home[t];
    return 0;
}

static bool begin_group(void)
{
    const Op *o = &g.op[g.at];
    const Val a = o->s[o->code == O_STORE];
    const AddrExpr p = addr_expr_of(a);
    int32_t offset = 0;
    int reg = base_register(p.root, &offset);
    const bool again = a.kind == V_TEMP && g.home[a.v] == REG_A0 && reg;
    if (!again && !is_free(REG_A0)) {
        evict(REG_A0);
        give(REG_A0);
        reg = base_register(p.root, &offset);
    }
    if (!reg || !fits(g.group.low - offset, 12) || !fits(p.offset - offset, 12)) return false;
    const int slow = g.labels + 1;
    g.labels += 2;
    put(R_ADDI, REG_A0, reg, 0, g.group.low - offset);
    put(R_LI, REG_T1, 0, 0, g.group.bytes - 1);
    put(R_LINK_T0, 0, 0, 0, (o->sub ? SYM_NEAR_STACK : SYM_NEAR_LOAD) + g.group.store);
    put(R_BEQZ, REG_A0, 0, 0, slow);
    put(R_MV, REG_T0, REG_A0, 0, 0);
    g.group.begin = g.lines;
    put(R_BEQ, REG_ZERO, REG_ZERO, 0, slow + 1);
    put(R_LABEL, 0, 0, 0, slow);
    if (again) put(R_ADDI, REG_A0, reg, 0, p.offset - offset);
    g.group.end = slow + 1;
    g.naccess = 0;
    return g.grouped = true;
}

static int memory_symbol(const Op *o)
{
    const int width = o->aux == 8 ? 0 : o->aux == 16 ? 1 : 2;
    if (o->sub == NO_SEGMENT) return SYM_INTERP;
    return SYM_MEMORY + o->sub * MEMORY_ROUTINES + (o->code == O_LOAD ? 0 : o->code == O_LOAD_RMW ? 3 : 6) + width;
}

static void record_access(const Op *o, int from, int reg)
{
    if (g.grouped) g.access[g.naccess++] = (Access){ .from = from, .to = g.lines, .offset = addr_expr_of(o->s[o->code == O_STORE]).offset, .reg = (uint8_t)reg, .bits = (uint8_t)o->aux, .load = o->code != O_STORE };
}

static void load(const Op *o)
{
    move_to(REG_A0, o->s[0]);
    const int from = g.lines;
    if (g.fast && !o->sub) {
        const int label = ++g.labels, r = is_fixed(o->d) ? fixed_register(o->d.v) : REG_A0;
        if (full_registers) put(R_SUB, REG_T1, REG_A0, REG_T2, 0);
        put(R_BLTU, full_registers ? REG_T1 : REG_A0, REG_A6, 0, label);
        put(R_LINK_T0, 0, 0, 0, memory_symbol(o) | SYM_INLINE);
        put(R_LABEL, 0, 0, 0, label);
        put(R_ADD, REG_A0, REG_A0, REG_S11, 0);
        put(o->aux == 8 ? R_LBU : o->aux == 16 ? R_LHU : R_LW, r, REG_A0, 0, 0);
        record_access(o, from, r);
        if (r != REG_A0) return;
    } else {
        call(memory_symbol(o));
        record_access(o, from, REG_A0);
    }
    if (o->d.kind == V_TEMP && g.last[o->d.v] < 0) {
        unscratch(REG_A0);
        give(REG_A0);
    } else place(o->d, REG_A0);
}

static void store(const Op *o)
{
    const Val v = o->s[0], a = o->s[1];
    if (g.fast && !o->sub && is_free(REG_A1) && ((v.kind == V_TEMP && g.home[v.v] != REG_A0) || is_fixed(v))) {
        move_to(REG_A0, a);
        const int from = reg_of(v), slow = g.labels + 1, end = g.labels + 2;
        g.labels += 2;
        if (is_free(REG_A1) || from == REG_A1) {
            const int line = g.lines;
            if (full_registers) put(R_SUB, REG_T1, REG_A0, REG_T2, 0);
            else put(R_BLTU, REG_A0, REG_T2, 0, slow);
            put(R_BLTU, full_registers ? REG_T1 : REG_A0, REG_A6, 0, end);
            put(R_LABEL, 0, 0, 0, slow);
            put(R_MV, REG_A1, from, 0, 0);
            put(R_LINK_T0, 0, 0, 0, memory_symbol(o) | SYM_INLINE);
            put(R_LABEL, 0, 0, 0, end);
            put(R_ADD, REG_A0, REG_A0, REG_S11, 0);
            put(o->aux == 8 ? R_SB : o->aux == 16 ? R_SH : R_SW, from, REG_A0, 0, 0);
            record_access(o, line, from);
            return;
        }
        move_to(REG_A1, v);
    } else if (g.fast && !o->sub && is_free(REG_A1) && !(a.kind == V_TEMP && g.home[a.v] == REG_A1)) {
        const int slow = g.labels + 1, end = g.labels + 2;
        g.labels += 2;
        move_to(REG_A1, v);
        move_to(REG_A0, a);
        const int line = g.lines;
        if (full_registers) put(R_SUB, REG_T1, REG_A0, REG_T2, 0);
        else put(R_BLTU, REG_A0, REG_T2, 0, slow);
        put(R_BLTU, full_registers ? REG_T1 : REG_A0, REG_A6, 0, end);
        put(R_LABEL, 0, 0, 0, slow);
        put(R_LINK_T0, 0, 0, 0, memory_symbol(o) | SYM_INLINE);
        put(R_LABEL, 0, 0, 0, end);
        put(R_ADD, REG_A0, REG_A0, REG_S11, 0);
        put(o->aux == 8 ? R_SB : o->aux == 16 ? R_SH : R_SW, REG_A1, REG_A0, 0, 0);
        record_access(o, line, REG_A1);
        return;
    } else if (v.kind == V_TEMP && g.home[v.v] == REG_A0 && !(a.kind == V_TEMP && g.home[a.v] == REG_A1)) {
        move_to(REG_A1, v);
        move_to(REG_A0, a);
    } else {
        move_to(REG_A0, a);
        move_to(REG_A1, v);
    }
    const int line = g.lines;
    call(memory_symbol(o));
    record_access(o, line, REG_A1);
}

static bool is_home(Val a, uint32_t reg) { return a.kind == V_REG && a.v == reg; }

static int from_registers(const Op *o)
{
    if (o->code != O_PURE || o->n != 4 || !is_home(o->s[0], IR_CC_DST)) return -1;
    Helper h = { .code = helper_at((int)o->aux)->code, .equal = 1 };
    const Val by = o->s[3];
    if (is_home(by, IR_CC_OP)) return is_home(o->s[1], IR_CC_SRC) && is_home(o->s[2], IR_CC_SRC2) ? helper_id(h) : -1;
    if (h.code != IR_OP_FLAGS_ALL || by.kind != V_CONST || by.v < 2 || by.v > 41 || !is_zero(o->s[2])) return -1;
    if (by.v - CC_ADC < 4 || by.v - CC_SBB < 4) return -1;
    if (!is_home(o->s[1], IR_CC_SRC) && by.v - CC_LOGIC > 3) return -1;
    h.string = (uint8_t)by.v;
    return helper_id(h);
}

static void peek(const Op *o)
{
    static const uint8_t code[IR_LOADS] = { [IR_8U] = R_LBU, [IR_8S] = R_LB, [IR_16U] = R_LHU, [IR_16S] = R_LH, [IR_32U] = R_LW, [IR_32S] = R_LW };
    const int from = reg_of(o->s[0]), r = target(o->d, 1, o->s);
    put(code[o->aux], r, from, 0, (int32_t)o->s[1].v);
    finish(o->d, r);
}

static void help(const Op *o)
{
    const int direct = from_registers(o);
    for (int i = 0; i < o->n && direct < 0; i++) put(R_SW, reg_of(o->s[i]), REG_S0, 0, AT_ARGS + 4 * i);
    if (!is_free(REG_A0)) {
        const int t = resident(REG_A0);
        if (t < 0) {
            unscratch(REG_A0);
            give(REG_A0);
        } else if (g.last[t] <= g.at) {
            g.home[t] = 0;
            give(REG_A0);
        }
    }
    evict(REG_A0);
    scratch(REG_A0);
    call(SYM_HELPER + (direct < 0 ? (int)o->aux : direct));
    if (o->d.kind) place(o->d, REG_A0);
}

static void begin(const Op *o)
{
    const int at = temporary(), end = temporary(), refuse = g.labels + 1, go = g.labels + 2;
    g.labels += 2;
    load_into(at, o->s[0]);
    put(R_LW, end, REG_S0, 0, (int32_t)o->aux);
    put(R_ADD, at, at, end, 0);
    put(R_SLLI, at, at, 0, 20);
    load_into(end, o->s[1]);
    put(R_SLLI, end, end, 0, 20);
    put(R_BLT, REG_S10, REG_ZERO, 0, refuse);
    put(R_BLTU, at, end, 0, go);
    put(R_LABEL, 0, 0, 0, refuse);
    call(SYM_INTERP);
    put(R_LABEL, 0, 0, 0, go);
}

static void translate(const Op *o)
{
    int r;
    switch (o->code) {
    case O_MOV:
        if (o->d.kind == V_TEMP && o->s[0].kind == V_TEMP) {
            const int a = g.home[o->s[0].v];
            put(R_MV, target(o->d, 1, o->s), a, 0, 0);
        } else if (o->d.kind == V_REG && !is_fixed(o->d)) finish(o->d, reg_of(o->s[0]));
        else load_into(target(o->d, 0, NULL), o->s[0]);
        return;
    case O_ADD:
    case O_SUB:
    case O_MUL:
    case O_MULHU:
    case O_AND:
    case O_OR:
    case O_XOR:
        arithmetic(o);
        return;
    case O_SHL:
    case O_SHR:
    case O_SAR:
        shift(o);
        return;
    case O_ZEXT8:
    case O_ZEXT16:
    case O_SEXT8:
    case O_SEXT16:
    case O_NOT:
    case O_NEG:
    case O_EXTRACT_HIGH:
        unary(o);
        return;
    case O_DEPOSIT8:
    case O_DEPOSIT8_HIGH:
    case O_DEPOSIT16:
        deposit(o);
        return;
    case O_SETCOND:
        r = temporary();
        set_condition(o->sub, r, o->s[0], o->s[1]);
        place(o->d, r);
        return;
    case O_MOVCOND:
        choose(o);
        return;
    case O_LOW:
        put(R_AND, fixed_register(o->d.v), reg_of(o->s[0]), REG_A4, 0);
        return;
    case O_FULL:
        r = target(o->d, 0, NULL);
        put(R_LHU, r, REG_S0, 0, (int32_t)(4 * o->s[0].v + 2));
        put(R_SLLI, r, r, 0, 16);
        put(R_OR, r, r, fixed_register(o->s[0].v), 0);
        return;
    case O_WIDE:
        r = reg_of(o->s[0]);
        put(R_SW, r, REG_S0, 0, (int32_t)(4 * o->d.v));
        put(R_AND, fixed_register(o->d.v), r, REG_A4, 0);
        return;
    case O_GETENV:
    case O_GETX:
        r = target(o->d, 0, NULL);
        put(R_LW, r, REG_S0, 0, o->code == O_GETX ? AT_CELLS + 4 * (int)o->aux : field_offset(o->aux));
        finish(o->d, r);
        return;
    case O_SETENV:
    case O_SETX:
        put(R_SW, reg_of(o->s[0]), REG_S0, 0, o->code == O_SETX ? AT_CELLS + 4 * (int)o->aux : field_offset(o->aux));
        return;
    case O_LOAD:
    case O_LOAD_RMW:
        load(o);
        return;
    case O_STORE:
        store(o);
        return;
    case O_PLACE: {
        const int from = reg_of(o->s[0]);
        r = target(o->d, 1, o->s);
        put(R_ADD, r, from, REG_S11, 0);
        finish(o->d, r);
        return;
    }
    case O_PEEK:
        peek(o);
        return;
    case O_KEEP:
        g.free &= ~(1u << fixed_register(HELD) | 1u << fixed_register(HELD + 1));
        g.pool = g.free;
        g.fast = true;
        return;
    case O_PURE:
    case O_STATE:
        help(o);
        return;
    case O_BEGIN:
        begin(o);
        return;
    case O_RET:
        put(R_MV, REG_A0, reg_of(o->s[0]), 0, 0);
        return;
    case O_LEAVE:
        if (g.at != g.n - 1) cannot("an instruction goes on after it left");
        put(R_LEAVE, 0, 0, 0, 0);
        return;
    default:
        cannot("the direct back end has no code for an operation");
    }
}

static void find_uses(void)
{
    for (int i = 0; i < g.n; i++) {
        const Op *o = &g.op[i];
        for (int j = 0; j < o->n; j++) {
            if (o->s[j].kind != V_TEMP) continue;
            const uint32_t t = o->s[j].v;
            g.last[t] = i;
            if (o->code == O_LOAD || o->code == O_LOAD_RMW || o->code == O_RET || (o->code == O_STORE && j)) g.hint[t] = REG_A0;
            else if (o->code == O_STORE) g.hint[t] = REG_A1;
        }
    }
    for (int i = g.n - 1; i >= 0; i--) {
        const Op *o = &g.op[i];
        if (o->d.kind == V_TEMP && g.hint[o->d.v] && (o->code == O_ADD || o->code == O_ZEXT16 || o->code == O_MOV) && o->s[0].kind == V_TEMP &&
            g.last[o->s[0].v] == i && !g.hint[o->s[0].v]) g.hint[o->s[0].v] = g.hint[o->d.v];
    }
}

static bool writes(const Rv *v) { return v->code >= R_MV && v->code <= R_LW; }

static uint32_t reads_of(const Rv *v)
{
    const uint32_t a = 1u << v->a, b = 1u << v->b, c = 1u << v->c;
    if (v->code == R_LINK_T0 || v->code == R_LINK_RA) return 1u << REG_A0 | 1u << REG_A1;
    if (v->code == R_LABEL || v->code == R_LI || v->code >= R_RET) return 0;
    if (v->code == R_NOT || v->code == R_BEQZ || v->code == R_BNEZ) return a;
    if (v->code >= R_ADD && v->code <= R_SLTU) return b | c;
    if (v->code >= R_SB) return a | b;
    return b;
}

static bool dead_after(int line, int reg, uint32_t live)
{
    int open = 0;
    for (int i = line + 1; i < g.lines; i++) {
        const Rv *v = &out[i];
        if (reads_of(v) >> reg & 1) return false;
        if (v->code >= R_BEQZ && v->code <= R_BGEU) open++;
        else if (v->code == R_LABEL) {
            bool ahead = false;
            for (int k = i + 1; k < g.lines; k++) ahead |= out[k].code >= R_BEQZ && out[k].code <= R_BGEU && out[k].imm == v->imm;
            if (ahead) return false;
            for (int k = line + 1; k < i; k++) open -= out[k].code >= R_BEQZ && out[k].code <= R_BGEU && out[k].imm == v->imm;
        } else if (!open && writes(v) && v->a == reg) return true;
    }
    return !(live >> reg & 1);
}

static void end_group(void)
{
    static Rv fast[MAX_LINES];
    static const uint8_t from[] = { [8] = R_LBU, [16] = R_LHU, [32] = R_LW }, to[] = { [8] = R_SB, [16] = R_SH, [32] = R_SW };
    int n = 0, next = 0;
    uint32_t live = ~(1u << REG_T1);
    g.grouped = false;
    for (int i = g.group.begin + 2; i < g.lines; i++) {
        if (next == g.naccess || i < g.access[next].from) {
            fast[n++] = out[i];
            continue;
        }
        const Access *a = &g.access[next++];
        const bool moved = !a->load && n && fast[n - 1].code == R_MV && fast[n - 1].a == a->reg;
        const int reg = moved ? fast[n - 1].b : a->reg;
        fast[n++] = (Rv){ a->load ? from[a->bits] : to[a->bits], (uint8_t)reg, REG_T0, 0, a->offset - g.group.low };
        i = a->to - 1;
    }
    for (int i = 0; i < (int)sizeof pool; i++) if (is_free(pool[i])) live &= ~(1u << pool[i]);
    for (int i = n - 1; i >= 0; i--) {
        if (writes(&fast[i]) && !(live >> fast[i].a & 1)) {
            n--;
            memmove(&fast[i], &fast[i + 1], (size_t)(n - i) * sizeof *fast);
            continue;
        }
        if (writes(&fast[i])) live &= ~(1u << fast[i].a);
        live |= reads_of(&fast[i]);
    }
    put(R_LABEL, 0, 0, 0, g.group.end);
    if (g.lines + n > MAX_LINES) cannot("an instruction is too long");
    memmove(&out[g.group.begin + n], &out[g.group.begin], (size_t)(g.lines - g.group.begin) * sizeof *out);
    memcpy(&out[g.group.begin], fast, (size_t)n * sizeof *fast);
    g.lines += n;
}

static void drop_line(int line)
{
    memmove(&out[line], &out[line + 1], (size_t)(--g.lines - line) * sizeof *out);
}

static void rename_reads(Rv *v, int from, int to)
{
    const uint32_t read = reads_of(v);
    if (!(read >> from & 1)) return;
    if (v->code >= R_SB && v->a == from) v->a = (uint8_t)to;
    if (v->b == from) v->b = (uint8_t)to;
    if (v->c == from && v->code >= R_ADD && v->code <= R_SLTU) v->c = (uint8_t)to;
}

static int moved_size(int first, int line, int from, int to, bool keep)
{
    int size = 0;
    for (int i = first; i < line; i++) {
        Rv v = out[i];
        if (i > first) rename_reads(&v, from, to);
        if (writes(&v) && v.a == from) v.a = (uint8_t)to;
        size += text_size(&v) - text_size(&out[i]);
        if (keep) out[i] = v;
    }
    return size;
}

static bool move_up(int line)
{
    const int from = out[line].b, to = out[line].a;
    int first = -1, least = 0;
    for (int i = line - 1; i >= 0; i--) {
        const Rv *v = &out[i];
        const uint32_t read = reads_of(v);
        if (v->code == R_LABEL || v->code >= R_BEQZ || (writes(v) && v->a == to) || (v->code == R_NOT && v->a == from)) break;
        const bool defines = writes(v) && v->a == from;
        if (defines) {
            const int size = moved_size(i, line, from, to, false);
            if (first < 0 || size < least) {
                first = i;
                least = size;
            }
        }
        if (read >> to & 1 || (defines && !(read >> from & 1))) break;
    }
    if (first < 0) return false;
    moved_size(first, line, from, to, true);
    drop_line(line);
    return true;
}

static void mark_video_byte_loads(void)
{
    for (int i = 0; i + 3 < g.lines; i++) {
        Rv *const v = &out[i];
        const int kind = (v->imm & ~SYM_FLAGS) % MEMORY_ROUTINES;
        if (v->code != R_LINK_T0 || !(v->imm & SYM_INLINE) || kind > 5 || kind % 3) continue;
        const bool plain = v[1].code == R_LABEL && v[2].code == R_ADD && v[2].a == REG_A0 && v[2].b == REG_A0 && v[2].c == REG_S11 && v[3].code == R_LBU && v[3].a == REG_A0 && v[3].b == REG_A0 && !v[3].imm;
        if (plain && text_size(&v[2]) + text_size(&v[3]) == LOADED_BYTES) v->imm |= SYM_BYTE;
    }
}

static void tidy(void)
{
    uint32_t live = 0;
    for (int i = 0; i < g.n; i++) {
        if (g.op[i].code == O_RET) live |= 1u << REG_A0;
        if (is_fixed(g.op[i].d)) live |= 1u << fixed_register(g.op[i].d.v);
    }
    for (int i = 0; i < g.lines;) {
        const Rv v = out[i];
        const bool own = writes(&v) && g.pool >> v.a & 1;
        if (own && dead_after(i, v.a, live)) drop_line(i);
        else if (v.code != R_MV || !(g.pool >> v.b & 1) || !dead_after(i, v.b, live) || !move_up(i)) {
            i++;
            continue;
        }
        i = 0;
    }
}

Code generate(const Op *op, int n, const uint8_t *param, int params, bool body, bool fast)
{
    g = (State){ .op = op, .n = n, .param = param, .body = body, .fast = fast, .free = POOL, .pool = POOL };
    memset(g.last, -1, sizeof g.last);
    if (_setjmp(stop)) return (Code){ .why = stopped };
    for (int i = 0; i < params; i++) {
        g.offset[i] = g.data;
        g.data += param_bytes(param[i]);
    }
    if (g.data & 1) cannot("an odd number of constant bytes");
    for (int i = 0; i < n; i++) {
        bool many = op[i].d.kind == V_TEMP && op[i].d.v >= MAX_TEMPS;
        for (int j = 0; j < op[i].n; j++) many |= op[i].s[j].kind == V_TEMP && op[i].s[j].v >= MAX_TEMPS;
        if (many) cannot("an instruction has too many values");
    }
    find_uses();
    for (g.at = 0; g.at < g.n; g.at++) {
        g.nscratch = 0;
        if (!g.grouped && find_group()) begin_group();
        translate(&g.op[g.at]);
        track_address(&g.op[g.at]);
        for (int i = 0; i < g.nscratch; i++) give(g.scratch[i]);
        for (int t = 0; t < MAX_TEMPS; t++)
            if (g.home[t] && g.last[t] <= g.at) {
                give(g.home[t]);
                g.home[t] = 0;
            }
        if (g.grouped && g.at == g.group.last) end_group();
    }
    tidy();
    if (!full_registers) mark_video_byte_loads();
    if (g.body && !(g.lines && out[g.lines - 1].code == R_LEAVE)) {
        if (g.lines && out[g.lines - 1].code == R_LINK_T0) {
            const int symbol = out[--g.lines].imm;
            put(R_ADDI, REG_T0, REG_RA, 0, g.data);
            put(R_GOTO, 0, 0, 0, symbol);
        } else put(R_RET, 0, 0, 0, g.data);
    }
    Code code = { .rv = take((size_t)(g.lines + 1) * sizeof(Rv)), .n = g.lines, .data = g.data };
    memcpy(code.rv, out, (size_t)g.lines * sizeof(Rv));
    for (int i = 0; i < g.lines; i++) code.size += text_size(&out[i]);
    return code;
}

int text_size(const Rv *rv)
{
    const int a = rv->a, b = rv->b, c = rv->c, v = rv->imm;
    const bool small = compact(a) && compact(b);
    switch (rv->code) {
    case R_LABEL:
        return 0;
    case R_NOT:
    case R_LEAVE:
    case R_MV:
        return 2;
    case R_LI: {
        if (fits(v, 6)) return 2;
        if (fits(v, 12)) return 4;
        const int low = (int)(((uint32_t)v & 0xfff) ^ 0x800) - 0x800;
        const int high = (int32_t)((uint32_t)v + 0x800) >> 12;
        return (high && fits(high, 6) ? 2 : 4) + (!low ? 0 : fits(low, 6) ? 2 : 4);
    }
    case R_ADD:
        return a == b || a == c ? 2 : 4;
    case R_ADDI:
        return !v || (a == b && fits(v, 6)) ? 2 : 4;
    case R_AND:
    case R_OR:
    case R_XOR:
    case R_MUL:
        return (a == b || a == c) && small && compact(c) ? 2 : 4;
    case R_SUB:
        return a == b && small && compact(c) ? 2 : 4;
    case R_ANDI:
        return a == b && small && (fits(v, 6) || v == 255) ? 2 : 4;
    case R_SLLI:
        return a == b ? 2 : 4;
    case R_SRLI:
    case R_SRAI:
        return a == b && small ? 2 : 4;
    case R_LW:
    case R_SW:
        return small && v >= 0 && v < 128 && !(v & 3) ? 2 : 4;
    case R_LH:
    case R_LHU:
    case R_SH:
        return small && (!v || v == 2) ? 2 : 4;
    case R_LBU:
    case R_SB:
        return small && v >= 0 && v < 4 ? 2 : 4;
    case R_BEQZ:
    case R_BNEZ:
        return compact(a) ? 2 : 4;
    case R_RET:
        return v ? 4 : 2;
    default:
        return 4;
    }
}

const char *symbol_name(int symbol, char name[48])
{
    static const char *const memory[MEMORY_ROUTINES] = { "ld8", "ld16", "ld32", "ldw8", "ldw16", "ldw32", "st8", "st16", "st32" };
    static const char *const segment[NO_SEGMENT] = { "", "_es", "_cs", "_ss", "_ds", "_fs", "_gs" };
    const int id = symbol & ~SYM_FLAGS;
    char helper[32];
    if (id >= SYM_BODY) snprintf(name, 48, "B%d", id - SYM_BODY);
    else if (id == SYM_CHECK) strcpy(name, "check");
    else if (id == SYM_GUARD) strcpy(name, "guard");
    else if (id == SYM_INTERP) strcpy(name, "interp");
    else if (id == SYM_NEAR_LOAD || id == SYM_NEAR_STORE) strcpy(name, id == SYM_NEAR_LOAD ? "near_load" : "near_store");
    else if (id == SYM_VIDEO || id == SYM_VIDEO + 1) sprintf(name, "v_%d", id - SYM_VIDEO + 6);
    else if (id == SYM_DRAWN) strcpy(name, "x_drawn");
    else if (id == SYM_NEAR_STACK || id == SYM_NEAR_STACK + 1) {
        near_stack_used[id - SYM_NEAR_STACK] = true;
        strcpy(name, id == SYM_NEAR_STACK ? "near_load_ss" : "near_store_ss");
    } else if (id >= SYM_HELPER) snprintf(name, 48, "c_%s", helper_name(id - SYM_HELPER, helper));
    else {
        memory_used[id] = true;
        if (symbol & SYM_BYTE) byte_load_used[id % MEMORY_ROUTINES / 3] = true;
        snprintf(name, 48, "%s%s%s", symbol & SYM_BYTE ? "b_" : symbol & SYM_INLINE ? "i_" : "", memory[id % MEMORY_ROUTINES], segment[id / MEMORY_ROUTINES]);
    }
    if (symbol & SYM_KEEP_RA) strcat(name, "_r");
    return name;
}

void print_charge(FILE *f, int count)
{
    if (timer_clock) fprintf(f, "771:\n.pushsection .charge,\"aR\"\n.word 771b,%d\n.popsection\n", count);
    else fprintf(f, "addi s10,s10,-%d\n", count);
}

void print_uncharged(FILE *f)
{
    if (timer_clock) fprintf(f, "772:\n.pushsection .charge,\"aR\"\n.word 772b,%d\n.popsection\n", BARTFILE_CHARGE_PASS);
}

void print_rv(FILE *f, const Rv *rv, const char *scope, int id)
{
    static const char *const x[] = { "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
                                     "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6" };
    static const char *const name[] = {
        [R_ADD] = "add", [R_SUB] = "sub", [R_MUL] = "mul", [R_MULHU] = "mulhu", [R_AND] = "and", [R_OR] = "or", [R_XOR] = "xor", [R_SLL] = "sll", [R_SRL] = "srl",
        [R_SRA] = "sra", [R_SLT] = "slt", [R_SLTU] = "sltu", [R_ADDI] = "addi", [R_ANDI] = "andi", [R_ORI] = "ori", [R_XORI] = "xori",
        [R_SLTI] = "slti", [R_SLTIU] = "sltiu", [R_SLLI] = "slli", [R_SRLI] = "srli", [R_SRAI] = "srai", [R_LB] = "lb", [R_LBU] = "lbu",
        [R_LH] = "lh", [R_LHU] = "lhu", [R_LW] = "lw", [R_SB] = "sb", [R_SH] = "sh", [R_SW] = "sw", [R_BEQZ] = "beqz", [R_BNEZ] = "bnez",
        [R_BEQ] = "beq", [R_BNE] = "bne", [R_BLT] = "blt", [R_BGE] = "bge", [R_BLTU] = "bltu", [R_BGEU] = "bgeu" };
    const char *a = x[rv->a], *b = x[rv->b], *n = rv->code < sizeof name / sizeof *name ? name[rv->code] : NULL;
    char symbol[48];
    switch (rv->code) {
    case R_LABEL:
        fprintf(f, ".L%s%d_%d:\n", scope, id, (int)rv->imm);
        return;
    case R_MV:
        fprintf(f, "mv %s,%s\n", a, b);
        return;
    case R_LI:
        fprintf(f, "li %s,%d\n", a, (int)rv->imm);
        return;
    case R_NOT:
        fprintf(f, "c.not %s\n", a);
        return;
    case R_RET:
        if (rv->imm) fprintf(f, "jr %d(ra)\n", (int)rv->imm);
        else fprintf(f, "ret\n");
        return;
    case R_LEAVE:
        fprintf(f, *scope == 'i' ? "cm.jt 0\n" : "j x_leave\n");
        return;
    case R_SLOW:
        if (rv->c) fprintf(f, "jal ra,.L%s%d_%d\n", scope, id, DRAWN_LABEL);
        print_uncharged(f);
        fprintf(f, "j S%d_%d\n", (int)rv->imm, rv->a | rv->b << 8);
        return;
    case R_AGAIN:
        if (rv->c) fprintf(f, "blez s10,.L%s%d_%d\n", scope, id, LATE_LABEL);
        else fprintf(f, "blez s10,T%d\n", (int)rv->imm);
        print_charge(f, rv->a | rv->b << 8);
        return;
    case R_LINK_T0:
    case R_LINK_RA:
        fprintf(f, "jal %s,%s\n", rv->code == R_LINK_T0 ? "t0" : "ra", symbol_name(rv->imm, symbol));
        return;
    case R_GOTO:
        fprintf(f, "j %s\n", symbol_name(rv->imm, symbol));
        return;
    case R_BEQZ:
    case R_BNEZ:
        fprintf(f, "%s %s,.L%s%d_%d\n", n, a, scope, id, (int)rv->imm);
        return;
    default:
        if (rv->code == R_BEQ && !rv->a && !rv->b) print_uncharged(f);
        if (rv->code >= R_BEQ && rv->code <= R_BGEU) fprintf(f, "%s %s,%s,.L%s%d_%d\n", n, a, b, scope, id, (int)rv->imm);
        else if (rv->code >= R_LB && rv->code <= R_SW) fprintf(f, "%s %s,%d(%s)\n", n, a, (int)rv->imm, b);
        else if (rv->code >= R_ADDI && rv->code <= R_SRAI) fprintf(f, "%s %s,%s,%d\n", n, a, b, (int)rv->imm);
        else fprintf(f, "%s %s,%s,%s\n", n, a, b, x[rv->c]);
    }
}
