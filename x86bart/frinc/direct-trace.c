#include <math.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include "direct-internal.h"

enum { NODES = 1200, GROUPS = 48, HOMES = 15, PLACES = 80, ITEMS = 2400, LINES = 3000, SPAN = 4000, EARLY = 4, PAGE_SPAN = 1024, KEYS = 1 << 14, NEGATIVE = 0xf800 };
enum { X_REG = 64, X_WORD, X_UPPER, X_LOAD, X_HOST, X_POISON };
enum { I_NODE, I_STORE, I_CHECK };

typedef struct {
    int n;
    uint32_t c;
} Arg;

typedef struct {
    int base, seg;
    uint32_t c;
} Lin;

typedef struct {
    uint8_t code, sub, n, size;
    bool hot;
    Arg s[4];
    uint32_t aux, most;
    int key, group, last, pos;
} Node;

typedef struct {
    int at;
    Lin v;
} Place;

typedef struct {
    Lin home[HOMES];
    Place place[PLACES];
    int n;
} Env;

typedef struct {
    int base, seg, low, high, cover_low, cover_high, anchor, host, parent, size;
    bool load, store, wrap, narrow, whole;
} Group;

typedef struct {
    int node, low, high;
} Root;

typedef struct {
    uint8_t what, size;
    int insn, node, group;
    Arg value;
    int32_t off;
    int env;
} Item_;

typedef struct {
    int16_t who[32];
    uint8_t loc[NODES];
    uint32_t held;
} Files;

static const uint8_t home_of[HOMES] = { 9, 18, 19, 20, 21, 22, 23, 24, 31, 30, 29, 17, 25, 28, 10 };
static const uint8_t pool[] = { 11, 12, 13, 15, 10, 6, 1, 5 }, borrowed[] = { REG_A4, REG_T3 };
enum { HOME_DST = 8, HOME_SRC, HOME_OP, HOME_ES, HOME_SS, HOME_DS, HOME_RET };

static Node node[NODES];
static Group group[GROUPS];
static Root root[GROUPS];
static Item_ item[ITEMS];
static Env now, *kept;
static Lin temp[256 * 64];
static bool written[256 * 64], marked[KEYS];
static int nnode, ngroup, nroot, nitem, nkept, op_index, insn_at, kept_at;
static bool folding, stored, loads_here, sharing;
static Files f;
static const Block *unit;
static Rv line[LINES], *lines;
static int nline, nlabel;
static jmp_buf stop;

static _Noreturn void cut(void) { _longjmp(stop, 1); }
void trace_reset(void) { kept = NULL; }

static const Lin NOTHING = { -1, -1, 0 };
static Lin fixed(uint32_t c) { return (Lin){ -1, -1, c }; }
static Lin of(int n) { return (Lin){ n, -1, 0 }; }
static bool is_fixed_value(Lin a) { return a.base < 0 && a.seg < 0; }
static bool same_lin(Lin a, Lin b) { return a.base == b.base && a.seg == b.seg && a.c == b.c; }
static uint32_t fill(uint32_t v) { return v ? 0xffffffffu >> __builtin_clz(v) : 0; }
static uint32_t most_of(Arg a) { return a.n < 0 ? a.c : node[a.n].most; }

static uint32_t bound(const Node *n)
{
    const uint32_t a = n->n ? most_of(n->s[0]) : 0, b = n->n > 1 ? most_of(n->s[1]) : 0;
    const bool by = n->n > 1 && n->s[1].n < 0;
    switch (n->code) {
    case O_AND:
        return a < b ? a : b;
    case O_OR:
    case O_XOR:
        return fill(a | b);
    case O_ADD:
        return a + b >= a ? a + b : ~0u;
    case O_SHR:
        return by ? a >> (b & 31) : a;
    case O_SHL:
        return by && !(b & 31 && a >> (32 - (b & 31))) ? a << (b & 31) : ~0u;
    case O_MUL:
        return (uint64_t)a * b >> 32 ? ~0u : a * b;
    case O_ZEXT16:
        return a < 0xffff ? a : 0xffff;
    case O_ZEXT8:
    case O_EXTRACT_HIGH:
        return 0xff;
    case O_SETCOND:
        return 1;
    case O_MOVCOND:
        return fill(most_of(n->s[2]) | most_of(n->s[3]));
    case O_DEPOSIT8:
        return a | 0xff;
    case O_DEPOSIT8_HIGH:
    case O_DEPOSIT16:
        return a | 0xffff;
    case X_REG:
        return full_registers || n->aux >= HOME_DST ? ~0u : 0xffff;
    case X_LOAD:
        return n->size == 4 ? ~0u : (1u << 8 * n->size) - 1;
    default:
        return ~0u;
    }
}

static void add_item(Item_ it)
{
    if (nitem == ITEMS) cut();
    it.insn = insn_at;
    item[nitem++] = it;
}

static int make_node(uint8_t code, uint8_t sub, uint32_t aux, uint8_t size, int n, const Arg *s, bool unique)
{
    if (!unique)
        for (int i = nnode - 1; i >= 0; i--) {
            const Node *o = &node[i];
            if (o->code != code || o->sub != sub || o->aux != aux || o->size != size || o->n != n) continue;
            int k = 0;
            while (k < n && o->s[k].n == s[k].n && o->s[k].c == s[k].c) k++;
            if (k == n) return i;
        }
    if (nnode == NODES) cut();
    Node *o = &node[nnode];
    *o = (Node){ .code = code, .sub = sub, .n = (uint8_t)n, .size = size, .aux = aux, .last = -1, .pos = -1, .group = -1 };
    for (int k = 0; k < n; k++) o->s[k] = s[k];
    o->most = bound(o);
    o->key = code == X_REG ? (int)aux : 64 + op_index * 4 + code % 4;
    if (code != X_REG) add_item((Item_){ .what = I_NODE, .node = nnode });
    return nnode++;
}

static int binary(OpCode code, Arg a, Arg b) { return make_node(code, 0, 0, 0, 2, (Arg[]){ a, b }, false); }

static Arg solid(Lin a)
{
    if (is_fixed_value(a)) return (Arg){ -1, a.c };
    int t = a.seg < 0 ? a.base : a.base < 0 ? a.seg : binary(O_ADD, (Arg){ a.base, 0 }, (Arg){ a.seg, 0 });
    if (a.c) t = binary(O_ADD, (Arg){ t, 0 }, (Arg){ -1, a.c });
    return (Arg){ t, 0 };
}

static Lin loose(Arg a) { return a.n < 0 ? fixed(a.c) : of(a.n); }

static Lin *place_at(int at, bool make)
{
    for (int i = 0; i < now.n; i++) if (now.place[i].at == at) return &now.place[i].v;
    if (!make) return NULL;
    if (now.n == PLACES) cut();
    now.place[now.n] = (Place){ at, NOTHING };
    return &now.place[now.n++].v;
}

static Lin word(int at)
{
    const Lin *p = place_at(at, false);
    return p ? *p : of(make_node(X_WORD, 0, (uint32_t)at, 0, 0, NULL, false));
}

static int home_index(uint32_t reg)
{
    const int r = fixed_register(reg);
    for (int i = 0; r && i < HOME_RET; i++) if (home_of[i] == r) return i;
    return -1;
}

static bool is_segment(Lin a)
{
    if (full_registers || a.base < 0 || a.seg >= 0 || a.c) return false;
    const Node *n = &node[a.base];
    if (n->code == X_REG) return n->aux >= HOME_ES && n->aux <= HOME_DS;
    return (n->code == X_WORD && n->aux >= 52 && n->aux < 76) || (n->code == O_SHL && n->s[1].n < 0 && n->s[1].c == 4);
}

static Lin zext16(Lin a);
static Lin calc(OpCode code, Lin a, Lin b);

static Lin value(Val a)
{
    switch (a.kind) {
    case V_CONST:
        return fixed(a.v);
    case V_TEMP:
        if (a.v >= sizeof temp / sizeof *temp || !written[a.v]) cut();
        return temp[a.v];
    case V_REG: {
        const int h = home_index(a.v);
        return h >= 0 ? now.home[h] : word(state_offset(a.v));
    }
    case V_SELECTOR:
        return zext16(calc(O_ADD, word(AT_RS), fixed(a.v)));
    case V_PARAGRAPH:
        return calc(O_SHL, zext16(calc(O_ADD, word(AT_RS), fixed(a.v >> 4))), fixed(4));
    default:
        cut();
    }
}

static Env before;
static int kept_insn[4097];

static int snapshot(void)
{
    if (kept_at != insn_at) {
        if (nkept == 4096) cut();
        kept_insn[nkept] = insn_at;
        kept[nkept++] = before;
        kept_at = insn_at;
    }
    if (stored && loads_here) cut();
    return nkept - 1;
}

static bool wraps(int base) { return !full_registers && node[base].most <= 0xffff; }

static bool fold(int base, int32_t c)
{
    if (folding && !marked[node[base].key]) return false;
    int i = 0;
    while (i < nroot && root[i].node != base) i++;
    if (i == nroot) {
        if (nroot == GROUPS) cut();
        root[nroot++] = (Root){ base, 0, 0 };
        add_item((Item_){ .what = I_CHECK, .group = -1 - i, .env = snapshot() });
    }
    if (c < root[i].low) root[i].low = c;
    if (c > root[i].high) root[i].high = c;
    return true;
}

static Lin zext16(Lin a)
{
    if (is_fixed_value(a)) return fixed(a.c & 0xffff);
    if (a.seg < 0 && a.base >= 0) {
        const Node *n = &node[a.base];
        if (!a.c && n->most <= 0xffff) return a;
        if (n->code == O_DEPOSIT16 && !a.c) return zext16(loose(n->s[1]));
        const int32_t c = (int32_t)(a.c - NEGATIVE < 0x10000 - NEGATIVE ? a.c - 0x10000 : a.c + 0x10000 < NEGATIVE ? a.c + 0x10000 : a.c);
        if (!full_registers && a.c && c > -0x8000 && c < 0x10000) {
            const int base = n->most <= 0xffff ? a.base : -1;
            if (base >= 0 && fold(base, c)) return (Lin){ base, -1, (uint32_t)c };
        }
    }
    const Arg s = solid(a);
    return of(make_node(O_ZEXT16, 0, 0, 0, 1, &s, false));
}

static Lin zext8(Lin a)
{
    if (is_fixed_value(a)) return fixed(a.c & 0xff);
    if (a.base >= 0 && a.seg < 0 && !a.c) {
        const Node *n = &node[a.base];
        if (n->most <= 0xff) return a;
        if (n->code == O_DEPOSIT8) return zext8(loose(n->s[1]));
        if (n->code == O_ZEXT16) return zext8(loose(n->s[0]));
    }
    const Arg s = solid(a);
    return of(make_node(O_ZEXT8, 0, 0, 0, 1, &s, false));
}

static bool mask_folded_to_zero;

static Lin shifted(Lin v, int by) { return !by ? v : calc(by > 0 ? O_SHL : O_SHR, v, fixed((uint32_t)(by > 0 ? by : -by))); }

static Lin masked_shift(Arg x, uint32_t mask, int by)
{
    const uint32_t full = fill(most_of(x));
    mask &= full & (by >= 0 ? ~0u >> by : ~0u << -by);
    mask_folded_to_zero |= !mask;
    if (!mask) return fixed(0);
    if (x.n < 0) return fixed(by >= 0 ? (x.c & mask) << by : (x.c & mask) >> -by);
    const Node o = node[x.n];
    const bool known = o.n > 1 && o.s[1].n < 0;
    if (o.code == O_OR) return calc(O_OR, masked_shift(o.s[0], mask, by), masked_shift(o.s[1], mask, by));
    if (o.code == O_SHL && known) return masked_shift(o.s[0], mask >> o.s[1].c, by + (int)o.s[1].c);
    if (o.code == O_SHR && known) return masked_shift(o.s[0], mask << o.s[1].c, by - (int)o.s[1].c);
    if (o.code == O_AND && known) return masked_shift(o.s[0], mask & o.s[1].c, by);
    const int low = __builtin_ctz(mask), high = 31 - __builtin_clz(mask);
    const uint32_t kept = by >= 0 ? mask << by : mask >> -by;
    const bool below = full & ((1u << low) - 1) && low + by > 0, above = high < 31 && full >> (high + 1) && high + by < 31;
    const bool holes = (mask >> low) & ((mask >> low) + 1);
    if (!below && !above && !holes) return shifted(loose(x), by);
    if (kept < 2048) return of(binary(O_AND, solid(shifted(loose(x), by)), (Arg){ -1, kept }));
    if (holes) return shifted(of(binary(O_AND, x, (Arg){ -1, mask })), by);
    if (!above) return shifted(shifted(loose(x), -low), low + by);
    const Lin top = shifted(loose(x), 31 - high);
    return below ? shifted(shifted(top, high - low - 31), low + by) : shifted(top, high + by - 31);
}

static Lin calc(OpCode code, Lin a, Lin b)
{
    if (is_fixed_value(a) && is_fixed_value(b)) {
        const uint32_t x = a.c, y = b.c;
        switch (code) {
        case O_ADD: return fixed(x + y);
        case O_SUB: return fixed(x - y);
        case O_MUL: return fixed(x * y);
        case O_MULHU: return fixed((uint32_t)((uint64_t)x * y >> 32));
        case O_AND: return fixed(x & y);
        case O_OR: return fixed(x | y);
        case O_XOR: return fixed(x ^ y);
        case O_SHL: return fixed(x << (y & 31));
        case O_SHR: return fixed(x >> (y & 31));
        case O_SAR: return fixed((uint32_t)((int32_t)x >> (y & 31)));
        default: cut();
        }
    }
    const bool mixes = code == O_ADD || code == O_MUL || code == O_MULHU || code == O_AND || code == O_OR || code == O_XOR;
    if (mixes && is_fixed_value(a)) return calc(code, b, a);
    if (code == O_SUB && is_fixed_value(b)) return calc(O_ADD, a, fixed(-b.c));
    if (code == O_ADD) {
        if (is_fixed_value(b)) return is_segment(a) && b.c ? (Lin){ -1, a.base, b.c } : (Lin){ a.base, a.seg, a.c + b.c };
        if (is_segment(b) && a.seg < 0) return (Lin){ a.base, b.base, a.c };
        if (is_segment(a) && b.seg < 0) return (Lin){ b.base, a.base, b.c };
        const uint32_t c = a.c + b.c;
        a.c = b.c = 0;
        return (Lin){ binary(O_ADD, solid(a), solid(b)), -1, c };
    }
    if (code == O_SUB && a.base == b.base && a.seg == b.seg) return fixed(a.c - b.c);
    if (is_fixed_value(b)) {
        const bool shift = code == O_SHL || code == O_SHR || code == O_SAR;
        if (shift) b.c &= 31;
        if (!b.c) return code == O_AND || code == O_MUL || code == O_MULHU ? fixed(0) : a;
        if (code == O_AND && b.c == 0xffff) return zext16(a);
        if (code == O_AND && b.c == 0xff) return zext8(a);
        if (code == O_AND && b.c == ~0u) return a;
        if (code == O_AND && a.base >= 0 && a.seg < 0 && !a.c && (node[a.base].code == O_OR || node[a.base].code == O_SHL || node[a.base].code == O_SHR)) {
            mask_folded_to_zero = false;
            const Lin part = masked_shift((Arg){ a.base, 0 }, b.c, 0);
            if (mask_folded_to_zero) return part;
        }
        if (code == O_MUL && !(b.c & (b.c - 1))) return calc(O_SHL, a, fixed((uint32_t)__builtin_ctz(b.c)));
        if (shift && code == O_SHR && most_of(solid(a)) >> b.c == 0) return fixed(0);
    } else if (same_lin(a, b)) {
        if (code == O_XOR) return fixed(0);
        if (code == O_AND || code == O_OR) return a;
    }
    return of(binary(code, solid(a), solid(b)));
}

static Lin unary(OpCode code, Lin a)
{
    if (code == O_ZEXT16) return zext16(a);
    if (code == O_ZEXT8) return zext8(a);
    if (is_fixed_value(a)) {
        switch (code) {
        case O_SEXT8: return fixed((uint32_t)(int32_t)(int8_t)a.c);
        case O_SEXT16: return fixed((uint32_t)(int32_t)(int16_t)a.c);
        case O_NOT: return fixed(~a.c);
        case O_NEG: return fixed(-a.c);
        case O_EXTRACT_HIGH: return fixed(a.c >> 8 & 0xff);
        default: cut();
        }
    }
    if (a.base >= 0 && a.seg < 0 && !a.c) {
        const Node *n = &node[a.base];
        if (code == O_EXTRACT_HIGH && n->code == O_DEPOSIT8_HIGH) return zext8(loose(n->s[1]));
        if (code == O_EXTRACT_HIGH && n->code == O_DEPOSIT8) return unary(code, loose(n->s[0]));
        if (code == O_EXTRACT_HIGH && n->most <= 0xffff) return calc(O_SHR, a, fixed(8));
        if (code == O_SEXT16 && n->most <= 0x7fff) return a;
        if (code == O_SEXT8 && n->most <= 0x7f) return a;
    }
    const Arg s = solid(a);
    return of(make_node(code, 0, 0, 0, 1, &s, false));
}

static Lin deposit(OpCode code, Lin a, Lin b)
{
    if (code == O_DEPOSIT8 && a.base >= 0 && a.seg < 0 && !a.c && node[a.base].code == O_DEPOSIT8) a = loose(node[a.base].s[0]);
    if (is_fixed_value(b)) {
        const uint32_t mask = code == O_DEPOSIT8 ? 0xff : code == O_DEPOSIT16 ? 0xffff : 0xff00, v = code == O_DEPOSIT8_HIGH ? b.c << 8 & mask : b.c & mask;
        if (is_fixed_value(a)) return fixed((a.c & ~mask) | v);
        if (code == O_DEPOSIT8) return calc(O_OR, calc(O_AND, a, fixed(~mask)), fixed(v));
    }
    if (same_lin(a, b) && code != O_DEPOSIT8_HIGH) return a;
    if (code == O_DEPOSIT8 && is_fixed_value(a) && !(a.c & 0xff)) return calc(O_OR, zext8(b), a);
    if (code == O_DEPOSIT8 && b.base >= 0 && node[b.base].code == O_ZEXT8 && !b.c && b.seg < 0) b = loose(node[b.base].s[0]);
    return of(make_node(code, 0, 0, 0, 2, (Arg[]){ solid(a), solid(b) }, false));
}

static bool holds(unsigned cond, uint32_t x, uint32_t y)
{
    switch (cond) {
    case IR_EQ: return x == y;
    case IR_NE: return x != y;
    case IR_LT: return (int32_t)x < (int32_t)y;
    case IR_GE: return (int32_t)x >= (int32_t)y;
    case IR_LE: return (int32_t)x <= (int32_t)y;
    case IR_GT: return (int32_t)x > (int32_t)y;
    case IR_LTU: return x < y;
    case IR_GEU: return x >= y;
    case IR_LEU: return x <= y;
    case IR_GTU: return x > y;
    default: cut();
    }
}

static int find_group(int base, int seg, int32_t c)
{
    const int span = full_registers ? PAGE_SPAN : SPAN;
    int first = -1;
    for (int i = 0; i < ngroup; i++) {
        Group *g = &group[i];
        if (g->base != base || g->seg != seg) continue;
        const int low = c < g->low ? c : g->low, high = c > g->high ? c : g->high;
        if (high - low <= span) return i;
        if (first < 0) first = i;
    }
    if (ngroup == GROUPS) cut();
    group[ngroup] = (Group){ .base = base, .seg = seg, .low = c, .high = c, .cover_low = c, .cover_high = c, .parent = full_registers ? -1 : first };
    add_item((Item_){ .what = I_CHECK, .group = ngroup, .env = snapshot() });
    const int h = make_node(X_HOST, 0, (uint32_t)ngroup, 0, 0, NULL, true);
    nitem--;
    group[ngroup].host = h;
    node[h].group = ngroup;
    return ngroup++;
}

static bool out_of_reach(uint32_t at, bool bytes)
{
    if (full_registers) return at >> 17 == 5 && !bytes;
    return at >= 0xa0000 && at < 0x110000;
}

static int reach(Lin a, int size, bool store, int32_t *off)
{
    if (out_of_reach(a.c, store && size < 4)) cut();
    if (a.base >= 0) marked[node[a.base].key] = true;
    if (!full_registers && a.base >= 0 && a.c && !wraps(a.base)) a = loose(solid(a));
    int32_t c = (int32_t)a.c;
    if (!full_registers && a.base >= 0 && c < 0) {
        int i = 0;
        while (i < nroot && root[i].node != a.base) i++;
        if (i == nroot || c < root[i].low) {
            a = loose(solid(a));
            c = 0;
        }
    }
    const int i = find_group(a.base, a.seg, c);
    if (c < group[i].low) group[i].low = c;
    if (c > group[i].high) group[i].high = c;
    for (int k = i; k >= 0; k = group[k].parent) {
        Group *g = &group[k];
        if (c < g->cover_low) g->cover_low = c;
        if (c > g->cover_high) g->cover_high = c;
        if (size > g->size) g->size = size;
        g->load |= !store;
        g->store |= store;
        g->narrow |= store && size < 4;
        g->whole |= store && size == 4;
    }
    *off = c;
    return i;
}

static Lin poison(void) { return of(make_node(X_POISON, 0, (uint32_t)insn_at, 0, 0, NULL, true)); }

static Lin less(Lin a, Lin b)
{
    if (is_fixed_value(a) && is_fixed_value(b)) return fixed(a.c < b.c);
    return of(make_node(O_SETCOND, IR_LTU, 0, 0, 2, (Arg[]){ solid(a), solid(b) }, false));
}

static Lin carry(Lin d, Lin s, Lin op)
{
    if (!is_fixed_value(op)) return poison();
    if (op.c == 1) return calc(O_AND, s, fixed(1));
    const uint32_t kind = op.c < 2 ? 0 : (op.c - 2) >> 2, size = (op.c - 2) & 3;
    const Lin mask = fixed(size == 0 ? 0xff : size == 1 ? 0xffff : ~0u);
    if (op.c > 45 || op.c < 2 || size == 3) return poison();
    switch (kind) {
    case 1:
        return less(calc(O_AND, d, mask), calc(O_AND, s, mask));
    case 3:
        return less(calc(O_AND, calc(O_ADD, d, s), mask), calc(O_AND, s, mask));
    case 5:
        return fixed(0);
    case 6:
    case 7:
    case 9:
        return calc(O_AND, s, fixed(1));
    case 8:
        return calc(O_AND, calc(O_SHR, s, fixed(8 * (1u << size) - 1)), fixed(1));
    default:
        return poison();
    }
}

static bool own_code(int n) { return n >= 0 && node[n].code == X_WORD && node[n].aux == (uint32_t)state_offset(IR_CS_BASE); }

static void run_op(const Op *o)
{
    Lin s[4], d = NOTHING;
    int32_t off;
    if (o->code != O_LOAD && o->code != O_LOAD_RMW && o->code != O_STORE && o->sub && o->code != O_SETCOND && o->code != O_MOVCOND) cut();
    for (int i = 0; i < o->n; i++) if (!(o->code == O_PURE) && !(o->code == O_FULL) && !(o->code == O_STATE)) s[i] = value(o->s[i]);
    switch (o->code) {
    case O_MOV:
        d = s[0];
        break;
    case O_ADD:
    case O_SUB:
    case O_MUL:
    case O_MULHU:
    case O_AND:
    case O_OR:
    case O_XOR:
    case O_SHL:
    case O_SHR:
    case O_SAR:
        d = calc(o->code, s[0], s[1]);
        break;
    case O_ZEXT8:
    case O_ZEXT16:
    case O_SEXT8:
    case O_SEXT16:
    case O_NOT:
    case O_NEG:
    case O_EXTRACT_HIGH:
        d = unary(o->code, s[0]);
        break;
    case O_LOW:
        d = zext16(s[0]);
        break;
    case O_FULL: {
        const int h = (int)o->s[0].v;
        const Lin *up = place_at(4 * h, false);
        if (up && same_lin(zext16(*up), now.home[h])) d = *up;
        else if (up) d = calc(O_OR, calc(O_AND, *up, fixed(0xffff0000)), now.home[h]);
        else d = calc(O_OR, calc(O_SHL, of(make_node(X_UPPER, 0, (uint32_t)(4 * h + 2), 0, 0, NULL, false)), fixed(16)), now.home[h]);
        break;
    }
    case O_WIDE:
        *place_at(4 * (int)o->d.v, true) = s[0];
        d = zext16(s[0]);
        break;
    case O_DEPOSIT8:
    case O_DEPOSIT8_HIGH:
    case O_DEPOSIT16:
        d = deposit(o->code, s[0], s[1]);
        break;
    case O_SETCOND:
        if (is_fixed_value(s[0]) && is_fixed_value(s[1])) d = fixed(holds(o->sub, s[0].c, s[1].c));
        else d = of(make_node(O_SETCOND, o->sub, 0, 0, 2, (Arg[]){ solid(s[0]), solid(s[1]) }, false));
        break;
    case O_MOVCOND:
        if (is_fixed_value(s[0]) && is_fixed_value(s[1])) d = holds(o->sub, s[0].c, s[1].c) ? s[2] : s[3];
        else if (same_lin(s[2], s[3])) d = s[2];
        else d = of(make_node(O_MOVCOND, o->sub, 0, 0, 4, (Arg[]){ solid(s[0]), solid(s[1]), solid(s[2]), solid(s[3]) }, false));
        break;
    case O_GETENV:
        d = word(field_offset(o->aux));
        break;
    case O_GETX:
        d = word(AT_CELLS + 4 * (int)o->aux);
        break;
    case O_SETENV:
        *place_at(field_offset(o->aux), true) = s[0];
        return;
    case O_SETX:
        *place_at(AT_CELLS + 4 * (int)o->aux, true) = s[0];
        return;
    case O_LOAD:
    case O_LOAD_RMW: {
        if (o->sub) cut();
        const int g = reach(s[0], (int)o->aux / 8, false, &off);
        const int n = make_node(X_LOAD, 0, (uint32_t)off, (uint8_t)(o->aux / 8), 1, (Arg[]){ { group[g].host, 0 } }, true);
        node[n].group = g;
        d = of(n);
        break;
    }
    case O_STORE: {
        if (o->sub) cut();
        const int size = (int)o->aux / 8;
        if (size == 1) for (; s[0].base >= 0 && s[0].seg < 0 && !s[0].c && (node[s[0].base].code == O_DEPOSIT8 || node[s[0].base].code == O_ZEXT8 || node[s[0].base].code == O_ZEXT16);)
            s[0] = loose(node[s[0].base].s[node[s[0].base].code == O_DEPOSIT8]);
        else if (size == 2 && s[0].base >= 0 && s[0].seg < 0 && !s[0].c && node[s[0].base].code == O_ZEXT16) s[0] = loose(node[s[0].base].s[0]);
        const int g = reach(s[1], size, true, &off);
        if (own_code(group[g].seg) || own_code(group[g].base)) cut();
        const Arg v = solid(s[0]);
        add_item((Item_){ .what = I_STORE, .size = (uint8_t)size, .node = group[g].host, .group = g, .value = v, .off = off });
        stored = true;
        return;
    }
    case O_RET:
        now.home[HOME_RET] = s[0];
        return;
    case O_PURE:
        d = helper_at((int)o->aux)->code == IR_OP_FLAGS_C ? carry(value(o->s[0]), value(o->s[1]), value(o->s[3])) : poison();
        break;
    default:
        cut();
    }
    if (o->d.kind == V_TEMP) {
        if (o->d.v >= sizeof temp / sizeof *temp) cut();
        temp[o->d.v] = d;
        written[o->d.v] = true;
    } else if (o->d.kind == V_REG) {
        const int h = home_index(o->d.v);
        if (h >= 0) now.home[h] = d;
        else *place_at(state_offset(o->d.v), true) = d;
    }
}

static void walk(const Block *b, int from, int to)
{
    nnode = ngroup = nroot = nitem = nkept = 0;
    kept_at = -1;
    op_index = 0;
    now.n = 0;
    insn_at = from;
    memset(written, 0, sizeof written);
    for (int i = 0; i < HOME_RET; i++) now.home[i] = of(make_node(X_REG, 0, (uint32_t)i, 0, 0, NULL, true));
    now.home[HOME_RET] = NOTHING;
    int last = -1;
    for (int p = 0; p < b->npart; p++) {
        if (b->own[p] < from || b->own[p] >= to) continue;
        if (b->own[p] != last) {
            insn_at = last = b->own[p];
            before = now;
            stored = loads_here = false;
            bool any = false;
            for (int q = p; q < b->npart && b->own[q] == last; q++)
                for (int i = 0; i < b->part[q].n; i++) any |= b->part[q].op[i].code == O_LOAD || b->part[q].op[i].code == O_LOAD_RMW;
            loads_here = any;
        }
        memset(written, 0, sizeof written);
        for (int i = 0; i < b->part[p].n; i++, op_index++) {
            if (b->part[p].op[i].code == O_LEAVE) continue;
            run_op(&b->part[p].op[i]);
        }
    }
}

static void heat(Arg a);

static void heat_node(int n)
{
    if (n < 0 || node[n].hot) return;
    node[n].hot = true;
    if (node[n].code == X_POISON) {
        insn_at = (int)node[n].aux;
        cut();
    }
    for (int k = 0; k < node[n].n; k++) heat(node[n].s[k]);
    if (node[n].code == X_HOST) {
        const Group *g = &group[node[n].group];
        heat_node(g->base);
        heat_node(g->seg);
        if (g->parent >= 0) heat_node(group[g->parent].host);
    }
}

static void heat(Arg a) { heat_node(a.n); }

static void heat_loads(int n)
{
    if (n < 0 || node[n].hot) return;
    if (node[n].code >= X_WORD) heat_node(n);
    else for (int k = 0; k < node[n].n; k++) heat_loads(node[n].s[k].n);
}

static void each(const Env *e, void (*visit)(int))
{
    for (int i = 0; i < HOMES; i++) {
        visit(e->home[i].base);
        visit(e->home[i].seg);
    }
    for (int i = 0; i < e->n; i++) {
        visit(e->place[i].v.base);
        visit(e->place[i].v.seg);
    }
}

static int need_at;

static void need_node(int n)
{
    if (n < 0) return;
    if (node[n].code == X_REG || (node[n].hot && node[n].pos >= 0 && node[n].pos <= need_at)) {
        if (node[n].last < need_at) node[n].last = need_at;
        return;
    }
    for (int k = 0; k < node[n].n; k++) need_node(node[n].s[k].n);
}

static void put(RvCode code, int a, int b, int c, int32_t imm)
{
    if (code == R_MV && a == b) return;
    if (nline == LINES) cut();
    lines[nline++] = (Rv){ (uint8_t)code, (uint8_t)a, (uint8_t)b, (uint8_t)c, imm };
}

static bool in_pool(int r)
{
    for (size_t i = 0; i < sizeof pool; i++) if (pool[i] == r) return true;
    return false;
}

static uint32_t regs_touched, regs_idle, regs_reserved;

static int grab(void)
{
    for (size_t i = 0; i < sizeof pool; i++)
        if (f.who[pool[i]] < 0 && !(f.held >> pool[i] & 1) && !(sharing && pool[i] == REG_RA)) {
            f.held |= 1u << pool[i];
            regs_touched |= 1u << pool[i];
            return pool[i];
        }
    cut();
}

static void drop(int r) { f.held &= ~(1u << r); }

static void settle(int n, int r)
{
    f.who[r] = (int16_t)n;
    f.loc[n] = (uint8_t)r;
    f.held = (f.held & ~(1u << r)) | regs_reserved;
    regs_touched |= 1u << r;
}

static void add_number(int d, int a, uint32_t c, int t)
{
    if (fits((int32_t)c, 12)) {
        if (c || d != a) put(c ? R_ADDI : R_MV, d, a, 0, (int32_t)c);
    } else if ((int32_t)c >= -4096 && (int32_t)c <= 4094) {
        put(R_ADDI, d, a, 0, (int32_t)c >> 1);
        put(R_ADDI, d, d, 0, (int32_t)c - ((int32_t)c >> 1));
    } else {
        put(R_LI, t, 0, 0, (int32_t)c);
        put(R_ADD, d, a, t, 0);
    }
}

static int arg_reg(Arg a, uint32_t *temps);

static void compute(int n, int d, const int *r, const Arg *s, uint32_t *temps)
{
    static const uint8_t by_reg[] = { [O_ADD] = R_ADD, [O_SUB] = R_SUB, [O_MUL] = R_MUL, [O_MULHU] = R_MULHU, [O_AND] = R_AND, [O_OR] = R_OR, [O_XOR] = R_XOR,
                                      [O_SHL] = R_SLL, [O_SHR] = R_SRL, [O_SAR] = R_SRA };
    static const uint8_t by_value[] = { [O_ADD] = R_ADDI, [O_AND] = R_ANDI, [O_OR] = R_ORI, [O_XOR] = R_XORI, [O_SHL] = R_SLLI, [O_SHR] = R_SRLI, [O_SAR] = R_SRAI };
    const Node *o = &node[n];
    const int32_t c = o->n > 1 ? (int32_t)s[1].c : 0;
    int t;
    switch (o->code) {
    case O_ADD:
        if (s[1].n < 0) {
            t = fits(c, 12) || (c >= -4096 && c <= 4094) ? 0 : d != r[0] ? d : grab();
            add_number(d, r[0], (uint32_t)c, t);
            if (t && t != d) *temps |= 1u << t;
            return;
        }
        put(R_ADD, d, d == r[1] ? r[1] : r[0], d == r[1] ? r[0] : r[1], 0);
        return;
    case O_SUB:
    case O_MUL:
    case O_MULHU:
    case O_AND:
    case O_OR:
    case O_XOR:
    case O_SHL:
    case O_SHR:
    case O_SAR:
        if (r[1] < 0) {
            const int shift = o->code == O_AND ? mask_shift((uint32_t)c) : 0;
            if (shift) {
                put(R_SLLI, d, r[0], 0, shift);
                put(R_SRLI, d, d, 0, shift);
            } else if (o->code == O_AND && c == 0xff && d >= 8 && d < 16) put(R_ANDI, d, r[0], 0, 255);
            else put(by_value[o->code], d, r[0], 0, c);
        } else {
            const bool turn = d == r[1] && o->code != O_SUB && o->code < O_SHL;
            put(by_reg[o->code], d, turn ? r[1] : r[0], turn ? r[0] : r[1], 0);
        }
        return;
    case O_ZEXT16:
        put(R_AND, d, r[0], REG_A4, 0);
        return;
    case O_ZEXT8:
        put(R_ANDI, d, r[0], 0, 255);
        return;
    case O_SEXT8:
    case O_SEXT16:
        put(R_SLLI, d, r[0], 0, o->code == O_SEXT16 ? 16 : 24);
        put(R_SRAI, d, d, 0, o->code == O_SEXT16 ? 16 : 24);
        return;
    case O_NOT:
        put(R_XORI, d, r[0], 0, -1);
        return;
    case O_NEG:
        put(R_SUB, d, REG_ZERO, r[0], 0);
        return;
    case O_EXTRACT_HIGH:
        put(R_SRLI, d, r[0], 0, 8);
        put(R_ANDI, d, d, 0, 255);
        return;
    case O_DEPOSIT8:
        t = grab();
        *temps |= 1u << t;
        if (most_of(s[1]) <= 0xff) {
            put(R_ANDI, t, r[0], 0, -256);
            put(R_OR, d, t, r[1], 0);
            return;
        }
        put(R_XOR, t, r[1], r[0], 0);
        put(R_ANDI, t, t, 0, 255);
        put(R_XOR, d, r[0], t, 0);
        return;
    case O_DEPOSIT16:
    case O_DEPOSIT8_HIGH:
        t = grab();
        *temps |= 1u << t;
        if (o->code == O_DEPOSIT8_HIGH) {
            put(R_SRLI, t, r[0], 0, 8);
            put(R_XOR, t, t, r[1], 0);
            put(R_ANDI, t, t, 0, 255);
            put(R_SLLI, t, t, 0, 8);
        } else {
            put(R_XOR, t, r[1], r[0], 0);
            put(R_AND, t, t, REG_A4, 0);
        }
        put(R_XOR, d, r[0], t, 0);
        return;
    case O_SETCOND: {
        static const uint8_t opposite[IR_CONDS] = { [IR_GEU] = IR_LTU, [IR_GE] = IR_LT, [IR_LEU] = IR_GTU, [IR_LE] = IR_GT };
        const int base = opposite[o->sub] ? opposite[o->sub] : o->sub;
        if (base == IR_EQ || base == IR_NE) {
            int x = r[0];
            if (s[1].n >= 0 || s[1].c) {
                if (r[1] < 0) put(R_ADDI, d, x, 0, -c);
                else put(R_SUB, d, x, r[1], 0);
                x = d;
            }
            if (base == IR_EQ) put(R_SLTIU, d, x, 0, 1);
            else put(R_SLTU, d, REG_ZERO, x, 0);
            return;
        }
        const bool unsign = base == IR_LTU || base == IR_GTU, less = base == IR_LT || base == IR_LTU;
        if (r[1] < 0) put(unsign ? R_SLTIU : R_SLTI, d, r[0], 0, c);
        else put(unsign ? R_SLTU : R_SLT, d, less ? r[0] : r[1], less ? r[1] : r[0], 0);
        if (opposite[o->sub]) put(R_XORI, d, d, 0, 1);
        return;
    }
    case O_MOVCOND: {
        static const struct { uint8_t code, swap; } skip[IR_CONDS] = {
            [IR_EQ] = { R_BNE, 0 }, [IR_NE] = { R_BEQ, 0 }, [IR_LTU] = { R_BGEU, 0 }, [IR_GEU] = { R_BLTU, 0 }, [IR_LT] = { R_BGE, 0 },
            [IR_GE] = { R_BLT, 0 }, [IR_GTU] = { R_BGEU, 1 }, [IR_LEU] = { R_BLTU, 1 }, [IR_GT] = { R_BGE, 1 }, [IR_LE] = { R_BLT, 1 } };
        const int label = ++nlabel, x = skip[o->sub].swap ? r[1] : r[0], y = skip[o->sub].swap ? r[0] : r[1];
        if (r[3] >= 0) put(R_MV, d, r[3], 0, 0);
        else put(R_LI, d, 0, 0, (int32_t)s[3].c);
        put(skip[o->sub].code, x, y, 0, label);
        if (r[2] >= 0) put(R_MV, d, r[2], 0, 0);
        else put(R_LI, d, 0, 0, (int32_t)s[2].c);
        put(R_LABEL, 0, 0, 0, label);
        return;
    }
    case X_WORD:
        put(R_LW, d, REG_S0, 0, (int32_t)o->aux);
        return;
    case X_UPPER:
        put(R_LHU, d, REG_S0, 0, (int32_t)o->aux);
        return;
    default:
        cut();
    }
}

static bool early(int n) { return node[n].code == O_MOVCOND || node[n].code == O_DEPOSIT8 || node[n].code == O_DEPOSIT16 || node[n].code == O_DEPOSIT8_HIGH; }

static bool immediate(int n, int k)
{
    const Node *o = &node[n];
    const int32_t c = (int32_t)o->s[k].c;
    if (o->s[k].n >= 0) return false;
    if (o->code == O_MOVCOND) return k > 1;
    if (k != 1) return false;
    if (o->code == O_ADD || o->code == O_SHL || o->code == O_SHR || o->code == O_SAR) return true;
    if (o->code == O_AND && mask_shift((uint32_t)c)) return true;
    if (o->code == O_AND || o->code == O_OR || o->code == O_XOR) return fits(c, 12);
    if (o->code != O_SETCOND) return false;
    if (o->sub == IR_EQ || o->sub == IR_NE) return c && fits(-c, 12);
    return (o->sub == IR_LT || o->sub == IR_LTU || o->sub == IR_GE || o->sub == IR_GEU) && fits(c, 12);
}

static int arg_reg(Arg a, uint32_t *temps)
{
    if (a.n < 0 && !a.c) return REG_ZERO;
    if (a.n >= 0 && f.loc[a.n]) return f.loc[a.n];
    const int t = grab();
    if (a.n < 0) {
        put(R_LI, t, 0, 0, (int32_t)a.c);
        *temps |= 1u << t;
        return t;
    }
    int r[4];
    uint32_t inner = 0;
    if (node[a.n].code == X_LOAD || node[a.n].code == X_HOST || node[a.n].code == X_REG) cut();
    for (int k = 0; k < node[a.n].n; k++) r[k] = immediate(a.n, k) ? -1 : arg_reg(node[a.n].s[k], &inner);
    compute(a.n, t, r, node[a.n].s, &inner);
    for (int i = 0; i < 32; i++) if (inner >> i & 1) drop(i);
    *temps |= 1u << t;
    return t;
}

static void release(uint32_t temps)
{
    for (int i = 0; i < 32; i++) if (temps >> i & 1) drop(i);
}

static void eval_into(int d, Lin v)
{
    uint32_t temps = 0;
    if (is_fixed_value(v)) {
        put(R_LI, d, 0, 0, (int32_t)v.c);
        return;
    }
    if (v.seg < 0 && !v.c && !f.loc[v.base]) {
        int r[4];
        const int n = v.base;
        if (node[n].code == X_LOAD || node[n].code == X_HOST || node[n].code == X_REG) cut();
        for (int k = 0; k < node[n].n; k++) r[k] = immediate(n, k) ? -1 : arg_reg(node[n].s[k], &temps);
        bool clash = false;
        for (int k = 1; k < node[n].n; k++) clash |= r[k] == d;
        clash |= node[n].code == O_MOVCOND && r[0] == d;
        const int to = clash ? grab() : d;
        compute(n, to, r, node[n].s, &temps);
        if (clash) {
            put(R_MV, d, to, 0, 0);
            drop(to);
        }
        release(temps);
        return;
    }
    const int a = arg_reg((Arg){ v.base >= 0 ? v.base : v.seg, 0 }, &temps);
    int from = a;
    if (v.base >= 0 && v.seg >= 0) {
        const int b = arg_reg((Arg){ v.seg, 0 }, &temps);
        put(R_ADD, d, a, b, 0);
        from = d;
    }
    const bool large = !(fits((int32_t)v.c, 12) || ((int32_t)v.c >= -4096 && (int32_t)v.c <= 4094));
    const int t = !large ? 0 : from != d ? d : grab();
    add_number(d, from, v.c, t);
    if (t && t != d) drop(t);
    release(temps);
}

static uint32_t used;

static void uses_node(int n)
{
    if (n < 0) return;
    if (f.loc[n]) {
        used |= 1u << f.loc[n];
        return;
    }
    for (int k = 0; k < node[n].n; k++) uses_node(node[n].s[k].n);
}

static bool needed(int at, int insn)
{
    const int cell = (at - AT_CELLS) / 4;
    if (at < AT_CELLS || cell >= CELLS || unit->term.taken.inner || unit->term.next.inner) return true;
    for (int p = 0; p < unit->npart; p++)
        for (int i = 0; unit->own[p] >= insn && i < unit->part[p].n; i++) if (unit->part[p].op[i].code == O_GETX && (int)unit->part[p].op[i].aux == cell) return true;
    return false;
}

static void trim(Env *e, int insn)
{
    int n = 0;
    for (int i = 0; i < e->n; i++) if (needed(e->place[i].at, insn)) e->place[n++] = e->place[i];
    e->n = n;
}

static void assign(const Env *e)
{
    uint32_t live = 0;
    used = 0;
    each(e, uses_node);
    live = used;
    for (int r = 1; r < 32; r++)
        if (f.who[r] >= 0 && !(live >> r & 1)) {
            f.loc[f.who[r]] = 0;
            f.who[r] = -1;
        }
    for (int i = 0; i < e->n; i++) {
        uint32_t temps = 0;
        const Lin v = e->place[i].v;
        const int at = e->place[i].at;
        if (v.base >= 0 && v.seg < 0 && !v.c && node[v.base].code == X_WORD && (int)node[v.base].aux == at) continue;
        int r;
        if (v.seg < 0 && !v.c) r = arg_reg((Arg){ v.base, v.c }, &temps);
        else if (is_fixed_value(v)) r = arg_reg((Arg){ -1, v.c }, &temps);
        else {
            r = grab();
            temps |= 1u << r;
            eval_into(r, v);
        }
        put(R_SW, r, REG_S0, 0, at);
        release(temps);
    }
    bool left[HOMES];
    int todo = 0;
    for (int i = 0; i < HOMES; i++) {
        const Lin v = e->home[i];
        left[i] = !(i == HOME_RET && same_lin(v, NOTHING)) && !(v.base >= 0 && v.seg < 0 && !v.c && f.loc[v.base] == home_of[i]);
        todo += left[i];
    }
    for (int guard = 0; todo; guard++) {
        int blocked = -1;
        bool done = false;
        if (guard > 200) cut();
        for (int i = 0; i < HOMES; i++) {
            if (!left[i]) continue;
            used = 0;
            for (int k = 0; k < HOMES; k++) {
                if (k == i || !left[k]) continue;
                uses_node(e->home[k].base);
                uses_node(e->home[k].seg);
            }
            const int d = home_of[i];
            if (used >> d & 1 || (d == REG_A0 && f.held >> d & 1)) {
                blocked = i;
                continue;
            }
            eval_into(d, e->home[i]);
            if (f.who[d] >= 0) f.loc[f.who[d]] = 0;
            f.who[d] = -1;
            if (in_pool(d)) f.held |= 1u << d;
            regs_touched |= 1u << d;
            const Lin v = e->home[i];
            if (v.base >= 0 && v.seg < 0 && !v.c && !f.loc[v.base]) {
                f.loc[v.base] = (uint8_t)d;
                f.who[d] = (int16_t)v.base;
            }
            left[i] = false;
            todo--;
            done = true;
        }
        if (done) continue;
        const int d = home_of[blocked], t = grab(), n = f.who[d];
        if (n < 0) cut();
        put(R_MV, t, d, 0, 0);
        f.who[d] = -1;
        settle(n, t);
    }
}

typedef struct {
    int label, insn, env;
    Files f;
} Stub;

typedef struct {
    uint8_t what, size, x, y, base, value;
    int label, back, fail, span;
    int32_t off;
    uint32_t live;
} Far;

enum { FAR_CHECK, FAR_STORE, FAR_LIMIT, FAR_ROW };

static Stub stub[128];
static Far far[64];
static int nstub, nfar, begin_at;

static Far *far_piece(void)
{
    if (nfar == sizeof far / sizeof *far) cut();
    far[nfar] = (Far){ .label = nlabel + 1, .back = nlabel + 2 };
    nlabel += 2;
    return &far[nfar++];
}

enum { HOLD_HOST = 1, HOLD_DELTA, HOLD_ROWS, HOLD_VIDEO, HOLD_PASSES = 4, OPEN_SPARE = 4 };

static uint8_t hold[GROUPS];
static int hold_cell[GROUPS], limit_cell[GROUPS], start_cell[GROUPS], hold_reg[GROUPS], limit_reg[GROUPS], before_loop;
static bool looping, opened, filming;

static bool video_group(const Group *g) { return full_registers && g->narrow && !g->whole && !g->load; }

static bool stays(int n)
{
    if (n < 0) return true;
    const Node *o = &node[n];
    if (o->code == X_REG) return same_lin(now.home[o->aux], of(n));
    if (o->code == X_WORD && (o->aux < AT_CELLS || o->aux >= AT_SAVE)) {
        const Lin *p = place_at((int)o->aux, false);
        return !p || same_lin(*p, of(n));
    }
    if (o->code >= X_REG) return false;
    for (int k = 0; k < o->n; k++) if (!stays(o->s[k].n)) return false;
    return true;
}

static int piece_of(int n)
{
    while (n >= 0 && node[n].code == O_DEPOSIT8) n = node[n].s[0].n;
    return n;
}

static bool keeps_piece(int n)
{
    if (stays(n)) return true;
    if (node[n].code != X_REG) return false;
    const Lin v = now.home[node[n].aux];
    return v.seg < 0 && !v.c && piece_of(v.base) == n;
}

static int span_of(const Group *g, int *fixed_part)
{
    const Node *o = g->base < 0 ? NULL : &node[g->base];
    for (int k = 0; o && o->code == O_ADD && k < 2; k++) {
        const uint32_t most = most_of(o->s[k]);
        if (o->s[k].n < 0 || o->s[!k].n < 0 || most >= 4096 || !stays(o->s[!k].n)) continue;
        *fixed_part = o->s[!k].n;
        const int span = (int)most + g->high - g->low + g->size;
        if (span <= 4096) return span;
    }
    return 0;
}

static int32_t steps_by(int base)
{
    enum { LONGEST_STEP = 2048 };
    if (base < 0 || base >= HOME_DST || node[base].code != X_REG || now.home[base].base != base || now.home[base].seg >= 0) return 0;
    const int32_t step = (int32_t)now.home[base].c;
    return step >= -LONGEST_STEP && step <= LONGEST_STEP ? step : 0;
}

static bool is_filmed_group(const Group *g) { return filming && video_group(g) && steps_by(g->base) && g->high - g->low <= 500; }

static int find_holds(const Block *b)
{
    bool used_cell[CELLS] = { false };
    int cell = CELLS, n = 0, fixed_part;
    memset(hold, 0, sizeof hold);
    if (!looping) return 0;
    for (int p = 0; p < b->npart; p++)
        for (int i = 0; i < b->part[p].n; i++) if (b->part[p].op[i].code == O_GETX || b->part[p].op[i].code == O_SETX) used_cell[b->part[p].op[i].aux] = true;
    for (int i = 0; i < ngroup; i++) {
        const Group *g = &group[i];
        if (!node[g->host].hot) continue;
        if (is_filmed_group(g)) {
            int *const own[] = { &hold_cell[i], &limit_cell[i], &start_cell[i] };
            int found = 0, left = cell;
            while (found < 3) {
                while (left && used_cell[left - 1]) left--;
                if (!left) break;
                *own[found++] = AT_CELLS + 4 * --left;
            }
            if (found < 3) cut();
            cell = left;
            hold[i] = HOLD_VIDEO;
            n++;
            continue;
        }
        const bool one = !g->low && !g->high && g->size == 1;
        const int kind = g->store && g->narrow && !g->load && !g->whole ? 0 : stays(g->base) ? HOLD_HOST : one && piece_of(g->base) >= 0 && keeps_piece(piece_of(g->base)) ? HOLD_DELTA : span_of(g, &fixed_part) ? HOLD_ROWS : 0;
        if (!kind || (opened && kind == HOLD_DELTA && g->store)) continue;
        if (kind != HOLD_ROWS) {
            while (cell && used_cell[cell - 1]) cell--;
            if (!cell) continue;
            hold_cell[i] = AT_CELLS + 4 * --cell;
        }
        hold[i] = (uint8_t)kind;
        n++;
    }
    return n;
}

static int fail_at(const Item_ *it)
{
    if (it->env < 0) return begin_at;
    if (sharing) cut();
    if (nstub == sizeof stub / sizeof *stub) cut();
    stub[nstub] = (Stub){ .label = ++nlabel, .insn = it->insn, .env = it->env, .f = f };
    return stub[nstub++].label;
}

static void branch(RvCode code, int a, int b, int label) { put(code, a, b, 0, label); }

static int hint_of(int n)
{
    for (int i = 0; i < HOME_RET; i++) if (now.home[i].base == n && now.home[i].seg < 0 && !now.home[i].c) return home_of[i];
    for (int e = nkept - 1; e >= 0; e--)
        for (int i = 0; i < HOME_RET; i++) if (kept[e].home[i].base == n && kept[e].home[i].seg < 0 && !kept[e].home[i].c) return home_of[i];
    return 0;
}

static void add_up(int d, int b, int32_t c, int seg)
{
    if (!c && b != REG_ZERO && seg) {
        put(R_ADD, d, b, seg, 0);
        return;
    }
    if (b == REG_ZERO) put(R_LI, d, 0, 0, c);
    else add_number(d, b, (uint32_t)c, d);
    if (seg) put(R_ADD, d, d, seg, 0);
}

static void find_page(int a, int y, int z, int v, int fail)
{
    put(R_SLLI, y, a, 0, 10);
    put(R_SRLI, y, y, 0, 18);
    put(R_ANDI, y, y, 0, -16);
    put(R_LW, z, REG_S0, 0, BARTFILE_PAGES);
    put(R_ADD, y, y, z, 0);
    put(R_LW, z, y, 0, 0);
    put(R_SRLI, v, a, 0, 12);
    branch(R_BNE, z, v, fail);
    put(R_LW, y, y, 0, 8);
}

static void check_real(const Item_ *it)
{
    Group *g = it->group >= 0 ? &group[it->group] : NULL;
    const int base = g ? g->base : root[-1 - it->group].node;
    uint32_t temps = 0;
    if (g && g->parent >= 0) {
        const Group *p = &group[g->parent];
        const int parent = arg_reg((Arg){ p->host, 0 }, &temps), h = grab();
        g->anchor = (g->low + g->high) / 2;
        add_number(h, parent, (uint32_t)(g->anchor - p->anchor), h);
        settle(g->host, h);
        return;
    }
    int low = 0, high = 0;
    for (int i = 0; i < nroot && (!g || g->wrap); i++) if (root[i].node == base) low = root[i].low, high = root[i].high;
    if (g && g->cover_low < low) low = g->cover_low;
    if (g && g->cover_high > high) high = g->cover_high;
    const bool wrap = !g || g->wrap;
    const int fail = fail_at(it), b = base >= 0 ? arg_reg((Arg){ base, 0 }, &temps) : REG_ZERO, seg = g && g->seg >= 0 ? arg_reg((Arg){ g->seg, 0 }, &temps) : 0;
    int x = 0, y = 0;
    if (wrap && low < 0) {
        x = grab();
        add_number(x, b, (uint32_t)low, x);
        branch(R_BLT, x, REG_ZERO, fail);
    }
    if (wrap && high > 0) {
        y = grab();
        add_number(y, b, (uint32_t)high, y);
        branch(R_BLTU, REG_A4, y, fail);
    }
    if (!g) {
        if (x) drop(x);
        if (y) drop(y);
        release(temps);
        return;
    }
    if (y) {
        if (seg) put(R_ADD, y, y, seg, 0);
    } else {
        y = grab();
        high = g->cover_high;
        add_up(y, b, high, seg);
    }
    if (g->store) branch(R_BGEU, y, REG_A6, fail);
    else {
        Far *p = far_piece();
        p->what = FAR_LIMIT;
        p->base = (uint8_t)y;
        p->x = (uint8_t)grab();
        drop(p->x);
        p->fail = fail;
        branch(R_BGEU, y, REG_A6, p->label);
        put(R_LABEL, 0, 0, 0, p->back);
    }
    if (g->store && !x && g->cover_low == high) branch(R_BLTU, y, REG_T2, fail);
    else if (g->store) {
        if (x && seg) put(R_ADD, x, x, seg, 0);
        else if (!x) {
            x = grab();
            low = g->cover_low;
            add_up(x, b, low, seg);
        }
        branch(R_BLTU, x, REG_T2, fail);
    } else if (x) {
        drop(x);
        x = 0;
    }
    release(temps);
    const int h = x ? x : y;
    g->anchor = x ? low : high;
    if (x) drop(y);
    put(R_ADD, h, h, REG_S11, 0);
    if (!fits(g->low - g->anchor, 12) || !fits(g->high - g->anchor, 12)) {
        const int middle = (g->low + g->high) / 2, t = grab();
        add_number(h, h, (uint32_t)(middle - g->anchor), t);
        drop(t);
        g->anchor = middle;
    }
    settle(g->host, h);
}

static bool near_calls;

static void put_far(const Far *p)
{
    put(R_LABEL, 0, 0, 0, p->label);
    if (p->what == FAR_LIMIT) {
        put(R_LW, p->x, REG_S0, 0, BARTFILE_RAM_END);
        branch(R_BLTU, p->base, p->x, p->back);
        branch(R_BEQ, REG_ZERO, REG_ZERO, p->fail);
        return;
    }
    if (p->what == FAR_ROW) {
        if (p->span > 1) {
            put(R_ADDI, p->y, p->base, 0, p->span - 1);
            put(R_XOR, p->y, p->y, p->base, 0);
            put(R_SRLI, p->y, p->y, 0, 12);
            put(R_BNEZ, p->y, 0, 0, p->fail);
        }
        find_page(p->base, p->y, p->value, p->size, p->fail);
        put(R_ADD, p->x, p->base, p->y, 0);
        branch(R_BEQ, REG_ZERO, REG_ZERO, p->back);
        return;
    }
    if (p->what == FAR_CHECK) {
        put(R_LI, p->y, 0, 0, 0xa0000);
        put(R_SUB, p->x, p->base, p->y, 0);
        if (opened && p->span > 1) branch(R_BGEU, p->x, REG_A4, p->fail);
        add_number(p->y, p->x, (uint32_t)p->span - 1, p->y);
        branch(R_BGEU, p->y, REG_A4, p->fail);
        put(R_LW, REG_A6, REG_S0, 0, BARTFILE_VIDEO);
        put(R_LW, REG_A6, REG_A6, 0, BARTFILE_WINDOW_WRITE);
        put(R_SLTU, p->y, p->y, REG_A6, 0);
        if (opened) put(R_LW, REG_A6, REG_S0, 0, BARTFILE_OPEN_BYTES);
        else put(R_LI, REG_A6, 0, 0, 0);
        put(R_BEQZ, p->y, 0, 0, p->fail);
        branch(R_BEQ, REG_ZERO, REG_ZERO, p->back);
        return;
    }
    static const uint8_t changed[] = { REG_A0, REG_A1, REG_T1, REG_T0 };
    uint32_t busy = p->live | 1u << p->base | 1u << p->value | (uint32_t)sharing << REG_RA;
    int spare[4];
    for (int i = 0; i < 4; i++) busy |= 1u << changed[i];
    for (int i = 0; i < 4; i++) {
        spare[i] = 0;
        if (!(p->live >> changed[i] & 1)) continue;
        for (size_t k = 0; k < sizeof pool && !spare[i]; k++) if (!(busy >> pool[k] & 1)) spare[i] = pool[k];
        busy |= 1u << spare[i];
        if (spare[i]) put(R_MV, spare[i], changed[i], 0, 0);
        else put(R_SW, changed[i], REG_S0, 0, AT_SAVE + 4 * i);
    }
    const int from = p->base == REG_A1 ? REG_T2 : REG_A1;
    put(R_MV, from, p->value, 0, 0);
    add_number(REG_T1, p->base, (uint32_t)p->off, REG_T1);
    put(R_MV, REG_A1, from, 0, 0);
    put(R_LINK_T0, 0, 0, 0, SYM_VIDEO + (p->size == 2));
    for (int i = 0; i < 4; i++) {
        if (!(p->live >> changed[i] & 1)) continue;
        if (spare[i]) put(R_MV, changed[i], spare[i], 0, 0);
        else put(R_LW, changed[i], REG_S0, 0, AT_SAVE + 4 * i);
    }
    branch(R_BEQ, REG_ZERO, REG_ZERO, p->back);
}

static void vacate(int r)
{
    const int n = f.who[r];
    if (n < 0 && f.held >> r & 1) cut();
    f.held |= 1u << r;
    if (n < 0) return;
    const int to = grab();
    put(R_MV, to, r, 0, 0);
    f.who[r] = -1;
    settle(n, to);
}

static void call_near(const Item_ *it)
{
    Group *g = &group[it->group];
    uint32_t temps = 0;
    vacate(REG_A0);
    vacate(REG_T1);
    vacate(REG_T0);
    if (g->base < 0) put(R_LI, REG_A0, 0, 0, g->low);
    else add_number(REG_A0, arg_reg((Arg){ g->base, 0 }, &temps), (uint32_t)g->low, REG_A0);
    release(temps);
    put(R_LI, REG_T1, 0, 0, g->high - g->low + g->size - 1);
    put(R_LINK_T0, 0, 0, 0, g->store ? SYM_NEAR_STORE : SYM_NEAR_LOAD);
    drop(REG_T0);
    drop(REG_T1);
    put(R_BEQZ, REG_A0, 0, 0, fail_at(it));
    g->anchor = g->low;
    settle(g->host, REG_A0);
}

static bool calls_near(const Group *g) { return near_calls && !video_group(g); }

static void find_row(int to, int a)
{
    put(R_XOR, to, a, REG_S11, 0);
    put(R_SRLI, to, to, 0, BARTFILE_LINEAR_BITS);
    put(R_BNEZ, to, 0, 0, begin_at);
    put(R_SRLI, to, a, 0, 9);
    put(R_ANDI, to, to, 0, -8);
    put(R_ADD, to, to, REG_T2, 0);
}

static void test_row(const Group *g, int row)
{
    if (g->store && g->load) {
        const int z = grab();
        put(R_LW, z, row, 0, 0);
        put(R_BEQZ, z, 0, 0, begin_at);
        drop(z);
    }
    put(R_LW, row, row, 0, 4 * g->store);
    put(R_BEQZ, row, 0, 0, begin_at);
}

static void test_range(int y, int a, int span, int fail)
{
    put(R_SUB, y, a, REG_T2, 0);
    branch(R_BGEU, y, REG_A6, fail);
    if (span <= OPEN_SPARE) return;
    const int z = grab();
    add_number(y, y, (uint32_t)(span - OPEN_SPARE), z);
    drop(z);
    branch(R_BGEU, y, REG_A6, fail);
}

static void find_open(const Group *g, int a, int y, int span, bool piece)
{
    const int rows = g->store ? begin_at : ++nlabel, found = ++nlabel;
    if (piece) put(R_ANDI, y, a, 0, -256);
    test_range(y, piece ? y : a, piece ? 256 + OPEN_SPARE - 1 : span, rows);
    put(R_MV, y, REG_S11, 0, 0);
    if (g->store) return;
    branch(R_BEQ, REG_ZERO, REG_ZERO, found);
    put(R_LABEL, 0, 0, 0, rows);
    const int z = grab(), v = grab();
    find_page(a, y, z, v, begin_at);
    drop(z);
    drop(v);
    put(R_LABEL, 0, 0, 0, found);
}

static void leave_video(const Group *g, int a, int y)
{
    if (!g->store || !g->narrow) return;
    put(R_SRLI, y, a, 0, 17);
    put(R_ADDI, y, y, 0, -5);
    put(R_BEQZ, y, 0, 0, begin_at);
}

static int next_idle(void)
{
    enum { FIRST = 4 };
    for (size_t i = FIRST; i < sizeof pool; i++)
        if (regs_idle >> pool[i] & 1 && !(regs_reserved >> pool[i] & 1)) {
            regs_reserved |= 1u << pool[i];
            return pool[i];
        }
    for (size_t i = 0; i < sizeof borrowed; i++)
        if (regs_idle & ~regs_reserved & 1u << borrowed[i]) {
            regs_reserved |= 1u << borrowed[i];
            return borrowed[i];
        }
    return 0;
}

static bool rv_uses_register(const Rv *rv, int r) { return rv->code != R_SLOW && rv->code != R_AGAIN && (rv->a == r || rv->b == r || rv->c == r); }

static void pick_registers(void)
{
    for (int i = 0; i < ngroup; i++) {
        hold_reg[i] = hold[i] && hold[i] != HOLD_ROWS ? next_idle() : 0;
        limit_reg[i] = hold[i] == HOLD_VIDEO && steps_by(group[i].base) > 0 ? next_idle() : 0;
    }
}

static bool loads_last(int reg) { return reg == REG_T0 || (reg && !in_pool(reg)); }

static void store_hold(int reg, int cell, int from)
{
    if (!reg || loads_last(reg)) put(R_SW, from, REG_S0, 0, cell);
    else put(R_MV, reg, from, 0, 0);
    f.held |= 1u << reg & regs_reserved;
}

static void load_last(void)
{
    for (int i = 0; i < ngroup; i++) {
        if (loads_last(hold_reg[i])) put(R_LW, hold_reg[i], REG_S0, 0, hold_cell[i]);
        if (loads_last(limit_reg[i])) put(R_LW, limit_reg[i], REG_S0, 0, limit_cell[i]);
    }
    regs_touched = 0;
}

static bool same_rows(int i, int k)
{
    const Group *a = &group[i], *b = &group[k];
    int x = -1, y = -1;
    return hold[i] == HOLD_ROWS && hold[k] == HOLD_ROWS && a->low == b->low && span_of(a, &x) == span_of(b, &y) && x == y && a->load == b->load && a->store == b->store && a->narrow == b->narrow;
}

static int last_of(const Group *g) { return g->high - g->low + g->size - 1; }

static void begin_video(int i)
{
    const Group *g = &group[i];
    const int last = last_of(g), home = home_of[g->base], x = grab(), y = grab(), w = grab(), z = grab();
    put(R_LI, y, 0, 0, g->low - 0xa0000);
    put(R_ADD, x, y, home, 0);
    put(R_LW, w, REG_S0, 0, BARTFILE_VIDEO);
    put(R_LW, z, w, 0, BARTFILE_WINDOW_ONE);
    branch(R_BGEU, x, z, OPEN_LABEL);
    put(R_ADDI, y, x, 0, last);
    branch(R_BGEU, y, z, OPEN_LABEL);
    put(R_SW, x, REG_S0, 0, start_cell[i]);
    if (steps_by(g->base) > 0) {
        put(R_LI, y, 0, 0, 0xa0000 - g->low - last);
        put(R_ADD, y, y, z, 0);
        store_hold(limit_reg[i], limit_cell[i], y);
    }
    put(R_LW, z, w, 0, BARTFILE_WINDOW_SPOT);
    put(R_LI, y, 0, 0, 4 * (g->low - 0xa0000));
    put(R_ADD, y, y, z, 0);
    store_hold(hold_reg[i], hold_cell[i], y);
    drop(z);
    drop(w);
    drop(y);
    drop(x);
}

static void check_video(const Item_ *it)
{
    Group *g = &group[it->group];
    uint32_t temps = 0;
    const bool up = steps_by(g->base) > 0;
    const int fail = fail_at(it), a = arg_reg((Arg){ g->base, 0 }, &temps), x = grab(), y = grab();
    const int limit = limit_reg[it->group] ? limit_reg[it->group] : y, from = hold_reg[it->group] ? hold_reg[it->group] : y;
    if (!up) put(R_LI, y, 0, 0, 0xa0000 - g->low);
    else if (limit == y) put(R_LW, y, REG_S0, 0, limit_cell[it->group]);
    branch(up ? R_BGEU : R_BLTU, a, up ? limit : y, fail);
    if (from == y) put(R_LW, y, REG_S0, 0, hold_cell[it->group]);
    put(R_SLLI, x, a, 0, 2);
    put(R_ADD, x, x, from, 0);
    drop(y);
    release(temps);
    g->anchor = g->low;
    settle(g->host, x);
}

static void put_drawn(void)
{
    enum { FROM = 11, TO = 12, LAST = 13 };
    put(R_LABEL, 0, 0, 0, DRAWN_LABEL);
    for (int i = 0; i < ngroup; i++) {
        if (hold[i] != HOLD_VIDEO) continue;
        put(R_LW, FROM, REG_S0, 0, start_cell[i]);
        put(R_LI, LAST, 0, 0, group[i].low - 0xa0000);
        put(R_ADD, TO, LAST, home_of[group[i].base], 0);
        put(R_LI, LAST, 0, 0, last_of(&group[i]));
        put(R_LINK_T0, 0, 0, 0, SYM_DRAWN);
    }
    if (regs_reserved >> REG_A4 & 1) put(R_LI, REG_A4, 0, 0, 0xffff);
    if (regs_reserved >> REG_T3 & 1) put(R_LW, REG_T3, REG_S0, 0, BARTFILE_WORDS_MASK);
    put(R_RET, 0, 0, 0, 0);
}

static void store_video(const Item_ *it, int v, int h)
{
    const int32_t at = 4 * (it->off - group[it->group].low);
    put(R_SB, v, h, 0, at);
    if (it->size == 1) return;
    const int t = grab();
    put(R_SRLI, t, v, 0, 8);
    put(R_SB, t, h, 0, at + 4);
    drop(t);
}

static void begin_hold(int i)
{
    const Group *g = &group[i];
    for (int k = 0; k < i; k++) if (same_rows(i, k)) return;
    uint32_t temps = 0;
    int fixed_part = -1;
    const int span = hold[i] == HOLD_ROWS ? span_of(g, &fixed_part) : g->high - g->low + g->size;
    const int base = hold[i] == HOLD_HOST ? g->base : hold[i] == HOLD_DELTA ? piece_of(g->base) : fixed_part;
    const int x = grab(), y = grab();
    int a = x;
    if (base < 0) put(R_LI, x, 0, 0, g->low);
    else if (g->low) add_number(x, arg_reg((Arg){ base, 0 }, &temps), (uint32_t)g->low, x);
    else a = arg_reg((Arg){ base, 0 }, &temps);
    if (hold[i] == HOLD_HOST && g->high == g->low && g->size > 1) {
        put(R_ANDI, y, a, 0, g->size - 1);
        put(R_BNEZ, y, 0, 0, begin_at);
    } else if (hold[i] == HOLD_HOST && span > 1) {
        put(R_ADDI, y, a, 0, span - 1);
        put(R_XOR, y, y, a, 0);
        put(R_SRLI, y, y, 0, 12);
        put(R_BNEZ, y, 0, 0, begin_at);
    }
    if (opened) {
        if (hold[i] == HOLD_ROWS) {
            test_range(y, a, span, begin_at);
        } else {
            find_open(g, a, y, span, hold[i] == HOLD_DELTA);
            if (hold[i] == HOLD_HOST) put(R_ADD, y, a, y, 0);
            store_hold(hold_reg[i], hold_cell[i], y);
        }
        drop(x);
        drop(y);
        release(temps);
        return;
    }
    leave_video(g, a, y);
    find_row(y, a);
    test_row(g, y);
    if (hold[i] == HOLD_ROWS) {
        add_number(x, a, (uint32_t)span - 1, y);
        leave_video(g, x, y);
        find_row(y, x);
        test_row(g, y);
    } else {
        if (hold[i] == HOLD_HOST) put(R_ADD, y, a, y, 0);
        store_hold(hold_reg[i], hold_cell[i], y);
    }
    drop(x);
    drop(y);
    release(temps);
}

static void use_hold(int i)
{
    Group *g = &group[i];
    uint32_t temps = 0;
    g->anchor = g->low;
    if (hold[i] == HOLD_HOST && hold_reg[i]) {
        settle(g->host, hold_reg[i]);
        return;
    }
    const int x = grab();
    if (!hold_reg[i]) put(R_LW, x, REG_S0, 0, hold_cell[i]);
    if (hold[i] == HOLD_DELTA) put(R_ADD, x, arg_reg((Arg){ g->base, 0 }, &temps), hold_reg[i] ? hold_reg[i] : x, 0);
    release(temps);
    settle(g->host, x);
}

static void check_open(const Item_ *it)
{
    Group *g = &group[it->group];
    uint32_t temps = 0;
    int a, back = 0;
    const int x = grab(), y = grab();
    if (g->base < 0) {
        a = x;
        put(R_LI, a, 0, 0, g->low);
    } else if (g->low) {
        a = x;
        add_number(a, arg_reg((Arg){ g->base, 0 }, &temps), (uint32_t)g->low, a);
    } else a = arg_reg((Arg){ g->base, 0 }, &temps);
    g->anchor = g->low;
    if (hold[it->group] != HOLD_ROWS) {
        const int fail = fail_at(it), span = g->high - g->low + g->size;
        const bool row = !g->store && span <= 2048, far = row || video_group(g);
        int label = fail;
        if (far) {
            Far *p = far_piece();
            p->what = row ? FAR_ROW : FAR_CHECK;
            p->x = (uint8_t)x;
            p->y = (uint8_t)y;
            p->base = (uint8_t)a;
            p->span = span;
            p->fail = fail;
            if (row) {
                p->value = (uint8_t)grab();
                p->size = (uint8_t)grab();
                drop(p->value);
                drop(p->size);
            }
            back = p->back;
            label = p->label;
        }
        put(R_SUB, y, a, REG_T2, 0);
        branch(R_BGEU, y, REG_A6, label);
        if (span > OPEN_SPARE) {
            add_number(y, y, (uint32_t)(span - OPEN_SPARE), y);
            branch(R_BGEU, y, REG_A6, row ? label : fail);
        }
    }
    put(R_ADD, x, a, REG_S11, 0);
    if (back) put(R_LABEL, 0, 0, 0, back);
    drop(y);
    release(temps);
    settle(g->host, x);
}

static void check_flat(const Item_ *it)
{
    Group *g = &group[it->group];
    if (calls_near(g)) {
        call_near(it);
        return;
    }
    if (hold[it->group] == HOLD_VIDEO) {
        check_video(it);
        return;
    }
    if (hold[it->group] == HOLD_HOST || hold[it->group] == HOLD_DELTA) {
        use_hold(it->group);
        return;
    }
    if (opened) {
        check_open(it);
        return;
    }
    const bool known = hold[it->group] == HOLD_ROWS;
    const int fail = known && g->size == 1 && g->high == g->low ? 0 : fail_at(it);
    uint32_t temps = 0;
    int a, x, y, back = 0;
    x = grab();
    y = grab();
    if (g->base < 0) {
        a = x;
        put(R_LI, a, 0, 0, g->low);
    } else if (g->low) {
        a = x;
        add_number(a, arg_reg((Arg){ g->base, 0 }, &temps), (uint32_t)g->low, a);
    } else a = arg_reg((Arg){ g->base, 0 }, &temps);
    g->anchor = g->low;
    const int span = g->high - g->low + g->size;
    const bool word = g->high == g->low && g->size == 4 && !known;
    if (word) {
        put(R_AND, y, a, REG_T3, 0);
        branch(R_BNE, y, REG_S11, fail);
    } else if (g->high == g->low && g->size > 1) {
        put(R_ANDI, y, a, 0, g->size - 1);
        put(R_BNEZ, y, 0, 0, fail);
    } else if (span > 1) {
        put(R_ADDI, y, a, 0, span - 1);
        put(R_XOR, y, y, a, 0);
        put(R_SRLI, y, y, 0, 12);
        put(R_BNEZ, y, 0, 0, fail);
    }
    if (g->store && g->narrow && !known) {
        put(R_SRLI, y, a, 0, 17);
        put(R_ADDI, y, y, 0, -5);
        if (video_group(g)) {
            Far *p = far_piece();
            p->what = FAR_CHECK;
            p->x = (uint8_t)x;
            p->y = (uint8_t)y;
            p->base = (uint8_t)a;
            p->span = span;
            p->fail = fail;
            back = p->back;
            put(R_BEQZ, y, 0, 0, p->label);
        } else put(R_BEQZ, y, 0, 0, fail);
    }
    if (!known && !word) {
        put(R_XOR, y, a, REG_S11, 0);
        put(R_SRLI, y, y, 0, BARTFILE_LINEAR_BITS);
        put(R_BNEZ, y, 0, 0, fail);
    }
    put(R_SRLI, y, a, 0, 9);
    put(R_ANDI, y, y, 0, -8);
    put(R_ADD, y, y, REG_T2, 0);
    if (g->store && g->load && !known) {
        const int z = grab();
        put(R_LW, z, y, 0, 0);
        put(R_BEQZ, z, 0, 0, fail);
        drop(z);
    }
    put(R_LW, y, y, 0, 4 * g->store);
    if (!known) put(R_BEQZ, y, 0, 0, fail);
    put(R_ADD, x, a, y, 0);
    if (back) put(R_LABEL, 0, 0, 0, back);
    drop(y);
    release(temps);
    settle(g->host, x);
}

static int near_host(const Group *g, int host, int32_t *off, uint32_t *temps)
{
    *off -= g->anchor;
    if (fits(*off, 12)) return host;
    const int t = grab();
    *temps |= 1u << t;
    put(R_LI, t, 0, 0, (int32_t)(((uint32_t)*off + 0x800) & ~0xfffu));
    put(R_ADD, t, t, host, 0);
    *off -= (int32_t)(((uint32_t)*off + 0x800) & ~0xfffu);
    return t;
}

static void expire(int at)
{
    for (int r = 1; r < 32; r++)
        if (f.who[r] >= 0 && node[f.who[r]].last <= at) {
            f.loc[f.who[r]] = 0;
            f.who[r] = -1;
        }
}

static void emit_node(int n, int at)
{
    int r[4];
    uint32_t temps = 0;
    Node *o = &node[n];
    int32_t off = 0;
    if (o->last <= at) return;
    if (o->code == X_LOAD) {
        off = (int32_t)o->aux;
        r[0] = near_host(&group[o->group], arg_reg(o->s[0], &temps), &off, &temps);
    } else for (int k = 0; k < o->n; k++) r[k] = immediate(n, k) ? -1 : arg_reg(o->s[k], &temps);
    if (!early(n)) expire(at);
    int d = 0;
    const int home = hint_of(n);
    if (home) {
        bool used_here = false;
        for (int k = 0; k < o->n; k++) used_here |= r[k] == home;
        if ((f.who[home] < 0 || node[f.who[home]].last <= at) && !(used_here && (o->code == O_MOVCOND || (early(n) && in_pool(home))))) d = home;
        if (d && f.who[d] >= 0 && node[f.who[d]].last <= at) {
            f.loc[f.who[d]] = 0;
            f.who[d] = -1;
        }
    }
    if (!d && !early(n) && temps) {
        for (int i = 0; i < 32 && !d; i++) if (temps >> i & 1) d = i;
        temps &= ~(1u << d);
    }
    if (!d) d = grab();
    if (o->code == X_LOAD) put(o->size == 1 ? R_LBU : o->size == 2 ? R_LHU : R_LW, d, r[0], 0, off);
    else compute(n, d, r, o->s, &temps);
    release(temps);
    settle(n, d);
}

static Arg low_byte(Arg a)
{
    while (a.n >= 0 && (node[a.n].code == O_DEPOSIT8 || node[a.n].code == O_DEPOSIT16 || node[a.n].code == O_DEPOSIT8_HIGH)) a = node[a.n].s[node[a.n].code != O_DEPOSIT8_HIGH];
    return a;
}

static void split_stores(void)
{
    for (int i = 0; i < nitem; i++) {
        Item_ *it = &item[i];
        if (it->what != I_STORE || it->size != 2 || it->value.n < 0 || node[it->value.n].code != O_DEPOSIT8_HIGH || !is_filmed_group(&group[it->group])) continue;
        if (nitem == ITEMS) cut();
        memmove(it + 1, it, (size_t)(nitem++ - i) * sizeof *it);
        const Node *o = &node[it->value.n];
        it[0].size = it[1].size = 1;
        it[0].value = low_byte(o->s[0]);
        it[1].value = low_byte(o->s[1]);
        it[1].off++;
        i++;
    }
}

static void produce(const Block *b, int from, int to, Trace *out)
{
    unit = b;
    trim(&now, to);
    for (int e = 0; e < nkept; e++) trim(&kept[e], kept_insn[e]);
    nline = nlabel = nstub = nfar = before_loop = 0;
    lines = line;
    regs_reserved = 0;
    memset(&f, 0, sizeof f);
    memset(f.who, -1, sizeof f.who);
    if (filming) split_stores();
    for (int i = 0; i < nitem; i++) {
        if (item[i].what == I_STORE) {
            heat(item[i].value);
            heat_node(item[i].node);
        } else if (item[i].what == I_CHECK) heat_node(item[i].group < 0 ? root[-1 - item[i].group].node : group[item[i].group].host);
    }
    each(&now, heat_node);
    for (int e = 0; e < nkept; e++) each(&kept[e], heat_loads);
    if (!find_holds(b) && looping) cut();
    int n = 0, early_checks = 0;
    for (int i = 0; i < nitem; i++) {
        Item_ it = item[i];
        if (it.what == I_NODE && !node[it.node].hot) continue;
        item[n++] = it;
    }
    nitem = n;
    for (int i = 0; i < nitem; i++) {
        const Item_ it = item[i];
        if (it.what != I_CHECK || it.group < 0) continue;
        Group *g = &group[it.group];
        if (g->seg >= 0 && node[g->seg].code != X_REG) continue;
        for (int k = 0; k < i; k++) {
            if (item[k].what != I_CHECK || item[k].group >= 0 || root[-1 - item[k].group].node != g->base) continue;
            item[k].group = it.group;
            g->wrap = true;
            memmove(&item[i], &item[i + 1], (size_t)(nitem - i - 1) * sizeof *item);
            nitem--;
            i--;
            break;
        }
    }
    for (int i = 0; i < nitem && early_checks < EARLY; i++) {
        Item_ it = item[i];
        if (it.what != I_CHECK || (it.group >= 0 && hold[it.group])) continue;
        const int base = it.group >= 0 ? group[it.group].base : root[-1 - it.group].node, seg = it.group >= 0 ? group[it.group].seg : -1;
        if ((base >= 0 && node[base].code != X_REG) || (seg >= 0 && node[seg].code != X_REG)) continue;
        it.env = -1;
        it.insn = from;
        memmove(&item[early_checks + 1], &item[early_checks], (size_t)(i - early_checks) * sizeof *item);
        item[early_checks++] = it;
    }
    for (int i = 0; i < nitem; i++) {
        if (item[i].what == I_NODE) node[item[i].node].pos = i;
        else if (item[i].what == I_CHECK && item[i].group >= 0) node[group[item[i].group].host].pos = i;
    }
    for (int i = 0; i < nitem; i++) {
        need_at = i;
        const Item_ *it = &item[i];
        if (it->what == I_NODE) {
            for (int k = 0; k < node[it->node].n; k++) need_node(node[it->node].s[k].n);
        } else if (it->what == I_STORE) {
            need_node(it->value.n);
            need_node(it->node);
        } else {
            if (it->group < 0) need_node(root[-1 - it->group].node);
            else {
                if (hold[it->group] != HOLD_HOST) need_node(group[it->group].base);
                need_node(group[it->group].seg);
                if (group[it->group].parent >= 0) need_node(group[group[it->group].parent].host);
            }
            if (it->env >= 0) each(&kept[it->env], need_node);
            else for (int k = 0; k < HOME_RET; k++) need_node(k);
        }
    }
    need_at = nitem;
    each(&now, need_node);
    for (int i = 0; i < HOME_RET; i++) settle(i, home_of[i]);
    begin_at = ++nlabel;
    bool begins = false;
    for (int i = 0; full_registers && i < nitem; i++) begins |= item[i].what == I_CHECK && !calls_near(&group[item[i].group]);
    if (begins && !opened) put(R_BNEZ, REG_A6, 0, 0, begin_at);
    if (looping) {
        pick_registers();
        for (int i = 0; i < ngroup; i++) if (hold[i] == HOLD_VIDEO) begin_video(i);
        for (int i = 0; i < ngroup; i++) if (hold[i] && hold[i] != HOLD_VIDEO) begin_hold(i);
        load_last();
        out->again = ++nlabel;
        const int first = ++nlabel;
        branch(R_BEQ, REG_ZERO, REG_ZERO, first);
        put(R_LABEL, 0, 0, 0, out->again);
        put(R_AGAIN, b->count & 255, b->count >> 8, filming, (int32_t)out->block);
        put(R_LABEL, 0, 0, 0, first);
        before_loop = nline;
    }
    for (int i = 0; i < nitem; i++) {
        const Item_ *it = &item[i];
        uint32_t temps = 0;
        begins |= it->what == I_CHECK && it->env < 0;
        if (it->what == I_NODE) emit_node(it->node, i);
        else if (it->what == I_STORE) {
            int32_t off = it->off;
            if (hold[it->group] == HOLD_VIDEO) {
                const int value = arg_reg(it->value, &temps);
                store_video(it, value, arg_reg((Arg){ it->node, 0 }, &temps));
                release(temps);
                expire(i);
                continue;
            }
            const int v = arg_reg(it->value, &temps), h = near_host(&group[it->group], arg_reg((Arg){ it->node, 0 }, &temps), &off, &temps);
            Far *p = video_group(&group[it->group]) ? far_piece() : NULL;
            if (p) {
                p->what = FAR_STORE;
                p->size = it->size;
                p->base = (uint8_t)h;
                p->value = (uint8_t)v;
                p->off = off;
                for (int r = 1; r < 32; r++) if (f.who[r] >= 0 && node[f.who[r]].last > i) p->live |= 1u << r;
                p->live |= regs_reserved;
                branch(R_BLTU, h, REG_A4, p->label);
            }
            put(it->size == 1 ? R_SB : it->size == 2 ? R_SH : R_SW, v, h, 0, off);
            if (p) put(R_LABEL, 0, 0, 0, p->back);
            release(temps);
        } else if (full_registers) check_flat(it);
        else check_real(it);
        expire(i);
    }
    assign(&now);
    if (to < b->nip && !sharing) put(R_SLOW, to & 255, to >> 8, 0, (int32_t)out->block);
    out->hot = nline - before_loop + before_loop / HOLD_PASSES;
    for (int i = before_loop; i < nline; i++) out->hot += line[i].code == R_LABEL ? -1 : line[i].code == R_LINK_T0 ? line[i].imm == SYM_NEAR_STORE ? 19 : 16 : 0;
    for (size_t i = 0; i < sizeof pool; i++) if (looping && !(regs_touched >> pool[i] & 1)) regs_idle |= 1u << pool[i];
    Rv *body = take((size_t)nline * sizeof *body);
    memcpy(body, line, (size_t)nline * sizeof *body);
    out->body = (Code){ .rv = body, .n = nline };
    nline = 0;
    if (begins) {
        put(R_LABEL, 0, 0, 0, begin_at);
        put(R_SLOW, from & 255, from >> 8, filming, (int32_t)out->block);
    }
    for (int i = 0; i < nstub; i++) {
        f = stub[i].f;
        f.held &= ~regs_reserved;
        put(R_LABEL, 0, 0, 0, stub[i].label);
        assign(&kept[stub[i].env]);
        put(R_SLOW, stub[i].insn & 255, stub[i].insn >> 8, filming, (int32_t)out->block);
    }
    for (int i = 0; i < nfar; i++) put_far(&far[i]);
    if (filming) put_drawn();
    Rv *rest = take((size_t)nline * sizeof *rest);
    memcpy(rest, line, (size_t)nline * sizeof *rest);
    for (size_t i = 0; filming && i < sizeof borrowed; i++) {
        bool free = true;
        for (int k = 0; k < out->body.n; k++) free &= !rv_uses_register(&body[k], borrowed[i]);
        for (int k = 0; k < nline; k++) free &= !rv_uses_register(&rest[k], borrowed[i]);
        regs_idle |= (uint32_t)free << borrowed[i];
    }
    out->stub = (Code){ .rv = rest, .n = nline };
    for (int i = 0; i < out->body.n; i++) out->body.size += text_size(&body[i]);
    for (int i = 0; i < nline; i++) out->stub.size += text_size(&rest[i]);
}

static bool find_loop(const Block *b, int block, Trace *out)
{
    const Term *end = &b->term;
    if (!full_registers || end->kind != T_BRANCH || end->taken.inner || end->next.inner || (end->taken.to == (uint32_t)block) == (end->next.to == (uint32_t)block)) return false;
    if (!kept) kept = take(4097 * sizeof *kept);
    static volatile bool found;
    found = false;
    looping = true;
    regs_idle = 0;
    for (volatile int round = 0; round < 2 && (!round || regs_idle); round++) {
        Trace t = { .block = block, .to = b->nip };
        if (_setjmp(stop)) break;
        memset(marked, 0, sizeof marked);
        folding = false;
        walk(b, 0, b->nip);
        for (int i = 0; i < nnode; i++) if (node[i].key >= KEYS) cut();
        folding = true;
        walk(b, 0, b->nip);
        insn_at = b->nip;
        produce(b, 0, b->nip, &t);
        if (!found || t.hot < out->hot) *out = t;
        found = true;
    }
    looping = false;
    regs_reserved = regs_idle = 0;
    return found;
}

static bool find_trace(const Block *b, int block, int from, Trace *out)
{
    if (!kept) kept = take(4097 * sizeof *kept);
    static volatile int to;
    for (to = b->nip - (b->term.kind == T_INTERP); to - from >= 2;) {
        *out = (Trace){ .block = block, .from = from, .to = to };
            if (_setjmp(stop)) {
            const int at = insn_at;
            to = at < to && at >= from ? at : to - 1;
            continue;
        }
        memset(marked, 0, sizeof marked);
        folding = false;
        walk(b, from, to);
        for (int i = 0; i < nnode; i++) if (node[i].key >= KEYS) cut();
        folding = true;
        walk(b, from, to);
        insn_at = to;
        produce(b, from, to, out);
        return true;
    }
    return false;
}

enum { CALL_COST = 4, ROUTINE_COST = 8 };

static int goes_to(const Ir *ir, const IrOp *o) { return o->code == IR_OP_JUMP ? position(ir, (uint32_t)o->args[0].value) : -1; }

double *find_heat(const Ir *ir, const int *function)
{
    enum { ROUNDS = 60, DEPTHS = 20, MOST_RUNS = 64, INNER = 32, LEAST_ROUNDS = 8 };
    static const double again = 7.0 / 8, passed_on = 0.5, most = 1e6, least = 0.5, weight = 0.4;
    const int n = ir->nblock;
    typedef struct { int from, to; double share; } Edge;
    int edges = 0, *reached = take((size_t)n * sizeof *reached), nedge = 0, ncall = 0;
    for (int b = 0; b < n; b++) for (int i = 0; i < ir->block[b].nop; i++) edges += goes_to(ir, &ir->block[b].op[i]) >= 0;
    Edge *edge = take((size_t)(edges + n) * sizeof *edge), *call = take((size_t)(edges + 1) * sizeof *call);
    for (int b = 0; b < n; b++)
        for (int i = 0; i < ir->block[b].nop; i++) {
            const int to = goes_to(ir, &ir->block[b].op[i]);
            if (to >= 0 && function[to] == function[b]) reached[to]++;
        }
    for (int b = 0; b < n; b++) {
        const int first = nedge, first_call = ncall;
        int back = 0;
        for (int i = 0; i < ir->block[b].nop; i++) {
            const int to = goes_to(ir, &ir->block[b].op[i]);
            if (to < 0) continue;
            if (function[to] != function[b]) {
                call[ncall++] = (Edge){ b, to, 0 };
                continue;
            }
            bool known = false;
            for (int e = first; e < nedge; e++) known |= edge[e].to == to;
            if (known) continue;
            edge[nedge++] = (Edge){ b, to, 0 };
            back += to <= b;
        }
        if (nedge == first && b + 1 < n && function[b + 1] == function[b] && (ncall > first_call || !reached[b + 1])) edge[nedge++] = (Edge){ b, b + 1, 0 };
        const int ahead = nedge - first - back;
        for (int e = first; e < nedge; e++) edge[e].share = edge[e].to <= b ? again / back : (back ? 1 - again : 1) / ahead;
        for (int e = first_call; e < ncall; e++) call[e].share = passed_on / (ncall - first_call);
    }
    memset(reached, 0, (size_t)n * sizeof *reached);
    for (int e = 0; e < nedge; e++) reached[edge[e].to]++;
    double *heat = take((size_t)n * sizeof *heat), *next = take((size_t)n * sizeof *next), *start = take((size_t)n * sizeof *start);
    double *runs = take((size_t)n * sizeof *runs), *more = take((size_t)n * sizeof *more);
    for (int b = 0; b < n; b++) heat[b] = start[b] = !b || function[b] != function[b - 1] ? 1 : reached[b] ? 0 : 0.5;
    for (int r = 0; r < ROUNDS; r++) {
        memcpy(next, start, (size_t)n * sizeof *next);
        for (int e = 0; e < nedge; e++) next[edge[e].to] += heat[edge[e].from] * edge[e].share;
        memcpy(heat, next, (size_t)n * sizeof *heat);
    }
    for (int f = 0; f < n; f++) runs[f] = 1;
    for (int r = 0; r < DEPTHS; r++) {
        for (int f = 0; f < n; f++) more[f] = 1;
        for (int e = 0; e < ncall; e++) {
            const double in = heat[call[e].from];
            more[function[call[e].to]] += runs[function[call[e].from]] * (in < MOST_RUNS ? in : MOST_RUNS) * call[e].share;
        }
        for (int f = 0; f < n; f++) runs[f] = more[f] < most ? more[f] : most;
    }
    for (int b = 0; b < n; b++) if (heat[b] < least) heat[b] = least;
    for (int e = 0; e < nedge; e++) if (edge[e].from == edge[e].to) heat[edge[e].to] = INNER * fmax(heat[edge[e].to], LEAST_ROUNDS);
    for (int b = 0; b < n; b++) heat[b] *= pow(runs[function[b]], weight);
    return heat;
}

static int cost_of(const Item *it, const Body *body)
{
    const Code *c = it->pattern < 0 ? &it->code : &body[it->pattern].code;
    int n = c->n + (it->pattern < 0 ? 0 : CALL_COST);
    for (int i = 0; i < c->n; i++) {
        const int code = c->rv[i].code;
        if (code == R_LABEL) n--;
        else if (code == R_LINK_RA || code == R_GOTO || (code == R_LINK_T0 && !(c->rv[i].imm & SYM_INLINE))) n += full_registers ? 2 * ROUTINE_COST : ROUTINE_COST;
        else if (code == R_LINK_T0) n -= 2;
    }
    return n;
}

static int most_gain(const void *a, const void *b)
{
    const Trace *x = a, *y = b;
    return x->worth != y->worth ? (x->worth < y->worth ? 1 : -1) : x->block != y->block ? x->block - y->block : x->from != y->from ? x->from - y->from : x->opened - y->opened;
}

static int by_place(const void *a, const void *b)
{
    const Trace *x = a, *y = b;
    return x->block != y->block ? x->block - y->block : x->from - y->from;
}

typedef struct {
    Trace *trace;
    int n, room;
} Choices;

static void add_choice(Choices *c, Trace t)
{
    if (c->n == c->room) {
        Trace *more = take((size_t)(2 * c->room) * sizeof *more);
        memcpy(more, c->trace, (size_t)c->n * sizeof *more);
        c->trace = more;
        c->room *= 2;
    }
    c->trace[c->n++] = t;
}

static bool measure(Trace *t, int was, double heat)
{
    t->heat = heat;
    t->gain = was - t->hot - 1;
    t->bytes = t->body.size + t->stub.size + 20;
    t->worth = t->gain * heat / t->bytes;
    return t->gain * 4 >= was;
}

enum { OPEN_ROOM = 3584, VIDEO_ROOM = 4608 };

static bool tests_range(const Trace *t) { return t->body.n && t->body.rv[0].code == R_BNEZ && t->body.rv[0].a == REG_A6; }

static bool open_twin(const Block *b, const Trace *closed, Trace *out)
{
    if (closed->from || closed->to < b->nip || !tests_range(closed)) return false;
    const int was = closed->gain + closed->hot + 1;
    opened = true;
    const bool good = find_loop(b, closed->block, out);
    opened = false;
    out->opened = true;
    out->place = closed->place;
    if (!good || !measure(out, was, closed->heat)) return false;
    out->worth = fmin(out->worth, closed->worth);
    return true;
}

static bool video_twin(const Block *b, const Trace *closed, Trace *out)
{
    if (closed->from || closed->to < b->nip || !tests_range(closed)) return false;
    const int was = closed->gain + closed->hot + 1;
    opened = filming = true;
    const bool good = find_loop(b, closed->block, out);
    opened = filming = false;
    bool held = false;
    for (int i = 0; good && i < ngroup; i++) held |= hold[i] == HOLD_VIDEO;
    out->opened = out->video = true;
    out->place = closed->place;
    if (!held || !measure(out, was, closed->heat)) return false;
    out->worth = fmin(out->worth, closed->worth) / 2;
    return true;
}

int choose_traces(const Block *block, int nblock, const Ir *ir, const double *heat, const Pick *pick, const int *use, long room, Trace **out, int *nopen, long *grown)
{
    Choices c = { .room = 256 };
    int places = 0;
    c.trace = take((size_t)c.room * sizeof *c.trace);
    *grown = *nopen = 0;
    *out = c.trace;
    if (paged || room <= 0) return 0;
    for (int b = 0, at = 0; b < nblock; at += block[b++].npart) {
        const Block *k = &block[b];
        const double hot = heat[k->ir - ir->block];
        if (k->inner || k->ir->kind != IR_CODE || !k->count || (!segmented && k->ir->key == IR_BUILT)) continue;
        for (int from = 0; from < k->nip; from++) {
            Trace t, called;
            if (!find_trace(k, b, from, &t)) continue;
            near_calls = full_registers;
            bool two = near_calls && find_trace(k, b, from, &called) && called.to == t.to;
            near_calls = false;
            int was = 0;
            for (int p = 0; p < k->npart; p++) if (k->own[p] >= from && k->own[p] < t.to && use[at + p] >= 0) was += cost_of(&pick->item[use[at + p]], pick->body);
            from = t.to - 1;
            t.place = called.place = places++;
            Trace loop;
            if (!t.from && t.to == k->nip && find_loop(k, b, &loop) && loop.hot < t.hot) {
                loop.place = t.place;
                t = loop;
            }
            Trace twin;
            const bool one = measure(&t, was, hot) || (t.gain > 0 && open_twin(k, &t, &twin));
            two = two && measure(&called, was, hot) && called.bytes < t.bytes && (!one || called.worth >= t.worth);
            if (two) add_choice(&c, called);
            if (two && one && t.gain > called.gain) {
                t.more = true;
                t.bytes -= called.bytes;
                t.worth = (t.gain - called.gain) * hot / t.bytes;
            }
            if (one && (!two || t.more)) add_choice(&c, t);
        }
    }
    qsort(c.trace, (size_t)c.n, sizeof *c.trace, most_gain);
    int lent = 0, filmed = 0;
    bool *twinned = take((size_t)(places + 1) * sizeof *twinned);
    memset(twinned, 0, (size_t)(places + 1) * sizeof *twinned);
    const int closed = c.n;
    for (int i = 0; i < closed; i++) {
        Trace t;
        if (twinned[c.trace[i].place] || !open_twin(&block[c.trace[i].block], &c.trace[i], &t)) continue;
        twinned[t.place] = true;
        add_choice(&c, t);
    }
    memset(twinned, 0, (size_t)(places + 1) * sizeof *twinned);
    for (int i = 0; i < closed; i++) {
        Trace t;
        if (twinned[c.trace[i].place] || !video_twin(&block[c.trace[i].block], &c.trace[i], &t)) continue;
        twinned[t.place] = true;
        add_choice(&c, t);
    }
    qsort(c.trace, (size_t)c.n, sizeof *c.trace, most_gain);
    Choices twin = { .room = 256 };
    twin.trace = take((size_t)twin.room * sizeof *twin.trace);
    int *kept_at_place = take((size_t)(places + 1) * sizeof *kept_at_place), n = 0;
    memset(kept_at_place, 0, (size_t)(places + 1) * sizeof *kept_at_place);
    for (int i = 0; i < c.n; i++) {
        Trace t = c.trace[i];
        const int at = kept_at_place[t.place] - 1;
        if (*grown + t.bytes > room) continue;
        if (t.opened) {
            int *const spent = t.video ? &filmed : &lent;
            if (at < 0 || !tests_range(&c.trace[at]) || *spent + t.bytes > (t.video ? VIDEO_ROOM : OPEN_ROOM)) continue;
            *spent += t.bytes;
            *grown += t.bytes;
            add_choice(&twin, t);
            continue;
        }
        if (t.more != (at >= 0)) continue;
        *grown += t.bytes;
        if (t.more) {
            t.bytes += c.trace[at].bytes;
            c.trace[at] = t;
        } else {
            c.trace[n++] = t;
            kept_at_place[t.place] = n;
        }
    }
    for (int i = 0; i < twin.n; i++) {
        if (!twin.trace[i].video) continue;
        for (int k = 0; k < twin.n; k++) twin.trace[i].more |= twin.trace[k].place == twin.trace[i].place && !twin.trace[k].video;
    }
    qsort(c.trace, (size_t)n, sizeof *c.trace, by_place);
    qsort(twin.trace, (size_t)twin.n, sizeof *twin.trace, by_place);
    c.n = n;
    for (int i = 0, k = 0; i < twin.n; i++) {
        while (k < n && by_place(&c.trace[k], &twin.trace[i]) < 0) k++;
        if (k == n || by_place(&c.trace[k], &twin.trace[i]) || !tests_range(&c.trace[k])) continue;
        if (c.trace[k].body.rv[0].imm != VIDEO_LABEL) c.trace[k].body.rv[0].imm = twin.trace[i].video ? VIDEO_LABEL : OPEN_LABEL;
        add_choice(&c, twin.trace[i]);
    }
    *nopen = c.n - n;
    *out = c.trace;
    return n;
}

enum { RUN = 8, RUN_USES = 48 };

typedef struct {
    int block, from, to, use, n, next;
} Window;

typedef struct {
    int first, count;
    bool taken, tried;
    int gain, bytes;
    Run run;
} Group_;

static bool plain(const Code *c)
{
    for (int i = 0; i < c->n; i++) {
        const int code = c->rv[i].code;
        if (code == R_LABEL || code == R_LINK_RA || code == R_LINK_T0 || code == R_GOTO || code == R_RET || code == R_LEAVE || code == R_SLOW || (code >= R_BEQZ && code <= R_BGEU)) return false;
    }
    return true;
}

static bool same_item(const Pick *pick, int a, int b)
{
    if (a == b) return true;
    if (a < 0 || b < 0) return false;
    const Item *x = &pick->item[a], *y = &pick->item[b];
    if (x->pattern != y->pattern) return false;
    if (x->pattern < 0) return x->code.n == y->code.n && !memcmp(x->code.rv, y->code.rv, (size_t)x->code.n * sizeof *x->code.rv);
    const int params = pick->body[x->pattern].shape.params;
    for (int i = 0; i < params; i++) if (!same(x->value[i], y->value[i])) return false;
    return true;
}

static uint32_t mark_of(const Pick *pick, int u)
{
    uint32_t h = 2166136261u;
    if (u < 0) return h;
    const Item *it = &pick->item[u];
    if (it->pattern < 0) for (int i = 0; i < it->code.n; i++) h = (h ^ it->code.rv[i].code ^ (uint32_t)it->code.rv[i].imm << 8 ^ (uint32_t)it->code.rv[i].a << 24) * 16777619u;
    else {
        h = (h ^ (uint32_t)it->pattern) * 16777619u;
        for (int i = 0; i < pick->body[it->pattern].shape.params; i++) h = (h ^ it->value[i].v) * 16777619u;
    }
    return h;
}

static bool find_run(const Block *b, int block, int from, int to, Run *run, int *hot)
{
    static Trace t;
    static volatile bool found;
    if (!kept) kept = take(4097 * sizeof *kept);
    found = false;
    sharing = true;
    t = (Trace){ .block = block, .from = from, .to = to };
    if (!_setjmp(stop)) {
        memset(marked, 0, sizeof marked);
        folding = false;
        walk(b, from, to);
        for (int i = 0; i < nnode; i++) if (node[i].key >= KEYS) cut();
        folding = true;
        walk(b, from, to);
        insn_at = to;
        produce(b, from, to, &t);
        found = true;
    }
    sharing = false;
    run->body = t.body;
    run->stub = t.stub;
    *hot = t.hot;
    return found;
}

static int by_site(const void *a, const void *b)
{
    const Site *x = a, *y = b;
    return x->block != y->block ? x->block - y->block : x->from - y->from;
}

Shared share_runs(const Block *block, int nblock, const Ir *ir, const double *heat, const Pick *pick, const int *use, const Trace *trace, int ntrace, long room, long *grown)
{
    enum { BUCKETS = 1 << 16 };
    Shared out = { 0 };
    if (paged || room <= 0) return out;
    int total = 0, nwindow = 0, roomy = 4096, ngroup_ = 0, deep = 1;
    for (int b = 0; b < nblock; b++) {
        total += block[b].nip;
        if (block[b].nip > deep) deep = block[b].nip;
    }
    Window *window = take((size_t)roomy * sizeof *window);
    int *bucket = take(BUCKETS * sizeof *bucket), *start = take((size_t)(nblock + 1) * sizeof *start), *at_of = take((size_t)(deep + 1) * sizeof *at_of);
    bool *busy = take((size_t)(total + 1) * sizeof *busy);
    memset(busy, 0, (size_t)(total + 1) * sizeof *busy);
    memset(bucket, -1, BUCKETS * sizeof *bucket);
    start[0] = 0;
    for (int b = 0; b < nblock; b++) start[b + 1] = start[b] + block[b].nip;
    for (int i = 0; i < ntrace; i++) memset(&busy[start[trace[i].block] + trace[i].from], 1, (size_t)(trace[i].to - trace[i].from));
    int *chain = NULL;
    Group_ *group_ = take((size_t)roomy * sizeof *group_);
    chain = take((size_t)roomy * sizeof *chain);
    for (int b = 0, at = 0; b < nblock; at += block[b++].npart) {
        const Block *k = &block[b];
        if (k->inner || k->ir->kind != IR_CODE || !k->count || k->nip < 2 || heat[k->ir - ir->block] <= 0) continue;
        for (int i = 0, p = 0; i <= k->nip; i++) {
            while (p < k->npart && k->own[p] < i) p++;
            at_of[i] = p;
        }
        for (int from = 0; from + 1 < k->nip; from++) {
            uint32_t h = 0;
            for (int to = from + 1; to <= k->nip && to <= from + RUN; to++) {
                const int i = to - 1;
                if (busy[start[b] + i] || (to == k->nip && k->term.kind == T_INTERP)) break;
                bool good = at_of[to] - at_of[from] <= RUN_USES;
                h = h * 31 + 7;
                for (int p = at_of[i]; p < at_of[to] && good; p++) {
                    const int u = use[at + p];
                    if (u >= 0 && pick->item[u].pattern < 0) good = plain(&pick->item[u].code);
                    h = (h ^ mark_of(pick, u)) * 16777619u;
                }
                if (!good) break;
                if (to == from + 1) continue;
                const bool leaves = to == k->nip && k->term.kind == T_LEAVE;
                const uint32_t slot = (h ^ (uint32_t)leaves * 0x9e3779b9u) >> 7 & (BUCKETS - 1);
                Window w = { b, from, to, at + at_of[from], at_of[to] - at_of[from], -1 };
                int g = bucket[slot];
                for (; g >= 0; g = chain[g]) {
                    const Window *o = &window[group_[g].first];
                    if (o->n != w.n || o->to - o->from != to - from || group_[g].run.leaves != leaves) continue;
                    const Block *q = &block[o->block];
                    int same_ = 0;
                    const int off = w.use - at - 0, base = o->use;
                    int oat = 0;
                    while (oat < q->npart && q->own[oat] < o->from) oat++;
                    while (same_ < w.n && same_item(pick, use[w.use + same_], use[base + same_]) && k->own[off + same_] - from == q->own[oat + same_] - o->from) same_++;
                    if (same_ == w.n) break;
                }
                if (nwindow == roomy) {
                    Window *more = take((size_t)(2 * roomy) * sizeof *more);
                    memcpy(more, window, (size_t)nwindow * sizeof *more);
                    window = more;
                    Group_ *wide = take((size_t)(2 * roomy) * sizeof *wide);
                    memcpy(wide, group_, (size_t)ngroup_ * sizeof *wide);
                    group_ = wide;
                    int *longer = take((size_t)(2 * roomy) * sizeof *longer);
                    memcpy(longer, chain, (size_t)ngroup_ * sizeof *longer);
                    chain = longer;
                    roomy *= 2;
                }
                if (g < 0) {
                    g = ngroup_++;
                    group_[g] = (Group_){ .first = -1, .run.leaves = leaves };
                    chain[g] = bucket[slot];
                    bucket[slot] = g;
                }
                w.next = group_[g].first;
                group_[g].first = nwindow;
                group_[g].count++;
                window[nwindow++] = w;
            }
        }
    }
    out.run = take((size_t)(ngroup_ + 1) * sizeof *out.run);
    out.site = take((size_t)(total + 1) * sizeof *out.site);
    double top = 0;
    for (int pass = 0; pass < 40; pass++) {
        double best = 0;
        for (int i = 0; i < ngroup_; i++) {
            Group_ *g = &group_[i];
            if (g->taken || g->count < 2) continue;
            const Window *w = &window[g->first];
            if (!g->tried) {
                int hot, was = 0;
                g->tried = true;
                if (!find_run(&block[w->block], w->block, w->from, w->to, &g->run, &hot)) {
                    g->taken = true;
                    continue;
                }
                for (int k = 0; k < w->n; k++) if (use[w->use + k] >= 0) was += cost_of(&pick->item[use[w->use + k]], pick->body);
                g->gain = was - hot - 2;
                g->bytes = g->run.body.size + g->run.stub.size + 4;
                g->run.u = take((size_t)w->n * sizeof *g->run.u);
                memcpy(g->run.u, &use[w->use], (size_t)w->n * sizeof *g->run.u);
                g->run.n = w->n;
                if (g->gain * 4 < was) {
                    g->taken = true;
                    continue;
                }
            }
            double gain = 0;
            int sites = 0, last_block = -1, last_from = 0;
            for (int k = g->first; k >= 0; k = window[k].next) {
                w = &window[k];
                bool open = w->block != last_block || w->to <= last_from;
                for (int j = w->from; j < w->to && open; j++) open = !busy[start[w->block] + j];
                if (!open) continue;
                sites++;
                last_block = w->block;
                last_from = w->from;
                gain += heat[block[w->block].ir - ir->block];
            }
            if (!sites) {
                g->taken = true;
                continue;
            }
            const int bytes = g->bytes + 4 * sites;
            const double worth = gain * g->gain / bytes;
            if (worth > best) best = worth;
            if (!pass || worth < top || bytes > room) continue;
            for (int k = g->first; k >= 0; k = window[k].next) {
                w = &window[k];
                bool open = true;
                for (int j = w->from; j < w->to && open; j++) open = !busy[start[w->block] + j];
                if (!open) continue;
                memset(&busy[start[w->block] + w->from], 1, (size_t)(w->to - w->from));
                out.site[out.nsite++] = (Site){ w->block, w->from, out.nrun };
            }
            g->taken = true;
            out.run[out.nrun++] = g->run;
            room -= bytes;
            *grown += bytes;
        }
        top = pass ? top * .7 : best;
    }
    qsort(out.site, (size_t)out.nsite, sizeof *out.site, by_site);
    return out;
}
