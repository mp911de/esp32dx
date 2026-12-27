#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "value.h"
#include "qgen.h"

#define VALUES 0x10000u
#define DEPTH 64
#define PATHS 4096

enum { ABSOLUTE_READ = 0x25, ABSOLUTE_WRITE = 0x26, DOS_CRITICAL = 0x2a, END_ALL_SECTIONS = 0x82 };

typedef struct { int from, to, end; bool returns; } Edge;

typedef struct {
    const Ir *ir;
    const uint8_t *calls, *open;
    Edge *edge;
    int *first;
    int path[DEPTH], exit[DEPTH], length, paths;
    bool back[DEPTH], bounded;
    uint8_t *used, *mine;
    bool replay;
} Search;

static bool condition_holds(uint64_t condition, uint32_t a, uint32_t b)
{
    switch (condition) {
    case IR_EQ: return a == b;
    case IR_NE: return a != b;
    case IR_LTU: return a < b;
    case IR_GEU: return a >= b;
    case IR_LEU: return a <= b;
    case IR_GTU: return a > b;
    case IR_LT: return (int32_t)a < (int32_t)b;
    case IR_GE: return (int32_t)a >= (int32_t)b;
    case IR_LE: return (int32_t)a <= (int32_t)b;
    case IR_GT: return (int32_t)a > (int32_t)b;
    default: return condition == IR_ALWAYS;
    }
}

static bool is_direct(const Value *v)
{
    uint16_t plus;
    if (v->sum) return value_is_word(v, &plus) && !v->from[2] && !v->from[3];
    for (int i = 0; i < 4; i++) if (v->from[i] && !v->copy[i]) return false;
    return true;
}

static bool test_passes(const Test *t, uint32_t source)
{
    if (!t->known) return true;
    uint32_t v = t->value.number;
    if (t->value.sum) v = (v & 0xffff0000u) | ((source + t->value.plus) & 0xffff);
    else for (int i = 0; i < 4; i++)
        if (t->value.from[i]) v = (v & ~(0xffu << 8 * i)) | (source >> 8 * (t->value.copy[i] - 1) & 0xff) << 8 * i;
    return condition_holds(t->condition, v, t->with) == t->taken;
}

static void apply_test(State *s, const IrOp *op, bool taken)
{
    Value a = state_get(s, &op->args[2]);
    uint64_t condition = op->args[1].value;
    int from = value_origin(&a, 4);
    if (op->args[0].value != 32 || a.kind || from == MIXED || op->args[3].kind != IR_ARG_CONST) return;
    uint32_t b = (uint32_t)op->args[3].value;
    bool holding = condition_holds(condition, a.number, b) == taken;
    if (from == FREE) s->dead |= !holding;
    if (from == FREE || SOURCE(from) != s->source) return;
    if (!s->test.known && !s->indexed) s->test = (Test){ a, condition, b, taken, is_direct(&a) };
    s->mask |= from & 15;
    s->taken &= holding;
    bool upper = taken ? condition == IR_LTU || condition == IR_LEU || condition == IR_EQ
                       : condition == IR_GEU || condition == IR_GTU || condition == IR_NE;
    uint32_t limit = b + (condition != IR_LTU && condition != IR_GEU);
    if (!upper || (s->limited && s->limit <= limit)) return;
    s->limited = true;
    s->limit = limit;
}

static int find_label(const IrBlock *b, uint64_t label)
{
    for (int i = 0; i < b->nop; i++)
        if (b->op[i].code == IR_OP_LABEL && b->op[i].args[0].value == label) return i;
    return -1;
}

static bool jumps_out(const IrBlock *b, int from, int to)
{
    for (int i = from; i < to; i++)
        if (b->op[i].code == IR_OP_JUMP || b->op[i].code == IR_OP_LEAVE) return true;
    return false;
}

static bool replay_range(State *s, const IrBlock *b, int end, bool replay)
{
    for (int i = 0; i < end; i++) {
        const IrOp *op = &b->op[i];
        if (op->code == IR_OP_BR) return false;
        if (op->code != IR_OP_BRCOND) {
            state_step(s, op);
            continue;
        }
        int label = find_label(b, op->args[4].value);
        if (label < i) return false;
        if (label < end && !jumps_out(b, i, label)) return false;
        apply_test(s, op, label < end);
        if (replay && !s->taken) return false;
        if (label < end) i = label;
    }
    return true;
}

static int exit_to(const IrBlock *b, const QgenJump *jump, int jumps, uint32_t key)
{
    int at = -1;
    for (int i = 0; i < jumps; i++) {
        if (jump[i].key != key) continue;
        if (at >= 0) return b->nop;
        at = jump[i].op;
    }
    return at;
}

static void forget_registers(State *s)
{
    for (int i = 0; i <= IR_EDI; i++) s->reg[i] = value_source(s, 4);
    for (int i = IR_EDI + 1; i < IR_REGS; i++) s->reg[i] = value_mixed();
    for (int i = IR_ES_BASE; i <= IR_GS_BASE; i++) s->reg[i] = value_base(s);
    for (int i = 0; i < IR_FIELDS; i++) s->env[i] = value_mixed();
    s->reg[IR_CS_BASE] = (Value){ .kind = CODE };
}

static void after_interrupt(State *s, uint64_t vector)
{
    Value top = s->reg[IR_ESP], stack = s->reg[IR_SS_BASE], before[IR_EDI + 1];
    bool flags_left = vector == ABSOLUTE_READ || vector == ABSOLUTE_WRITE;
    const Value *ax = &s->reg[IR_EAX];
    bool kept = vector == DOS_CRITICAL && !ax->kind && ax->from[1] == FREE && (ax->number >> 8 & 0xff) == END_ALL_SECTIONS;
    memcpy(before, s->reg, sizeof before);
    forget_registers(s);
    if (kept) memcpy(&s->reg[IR_EAX + 1], &before[IR_EAX + 1], (IR_EDI - IR_EAX) * sizeof *before);
    s->reg[IR_ESP] = flags_left ? value_sum(top, (Value){ .number = 2 }, true) : top;
    s->reg[IR_SS_BASE] = stack;
}

static void after_call(State *s)
{
    s->reg[IR_ESP] = value_source(s, 4);
    s->reg[IR_EAX] = s->reg[IR_EIP] = s->env[IR_DF] = value_mixed();
    s->reg[IR_CS_BASE] = (Value){ .kind = CODE };
    s->moved = false;
}

static bool run_path(State *s, const Search *f, int source, uint32_t value)
{
    memset(s, 0, offsetof(State, temp));
    memset(&s->cells, 0, sizeof *s - offsetof(State, cells));
    s->source = source;
    s->value = value;
    s->taken = true;
    forget_registers(s);
    for (int i = f->length - 1; i >= 0; i--) {
        const IrBlock *b = &f->ir->block[f->path[i]];
        if (!replay_range(s, b, f->exit[i], f->replay)) return false;
        if (f->back[i]) {
            if (b->op[0].code == IR_OP_NATIVE_INT) after_interrupt(s, b->op[0].args[0].value);
            else after_call(s);
            state_drop_cells(s, false);
        }
        if (s->moved) return false;
    }
    return s->reg[IR_EIP].kind == ENTRY;
}

typedef struct { uint32_t key, next; int kind, exit, back; } Step;
typedef struct Known {
    struct Known *more;
    uint64_t hash;
    int length, count;
    bool good, bounded;
    Step *step;
    uint16_t *used;
} Known;

enum { KNOWN = 4096 };
static Known *known[KNOWN];

void qgen_tables_forget(void)
{
    for (int i = 0; i < KNOWN; i++)
        for (Known *k = known[i], *more; k; k = more) {
            more = k->more;
            free(k->step);
            free(k->used);
            free(k);
        }
    memset(known, 0, sizeof known);
}

static uint64_t steps(const Search *f, Step *step)
{
    uint64_t hash = 14695981039346656037u;
    for (int i = 0; i < f->length; i++) {
        const IrBlock *b = &f->ir->block[f->path[i]];
        step[i] = (Step){ b->key, b->next, (int)b->kind, f->exit[i], i && f->back[i] };
        const uint32_t part[] = { b->key, b->next, (uint32_t)b->kind, (uint32_t)f->exit[i], (uint32_t)step[i].back };
        for (int j = 0; j < 5; j++) hash = (hash ^ part[j]) * 1099511628211u;
    }
    return hash ^ hash >> 32;
}

static bool replay(Search *f, int from, int mask, uint32_t limit, const Test *test)
{
    static State s;
    uint32_t count = 0, step = mask & 1 ? 1 : 0x100, end = mask & 2 ? VALUES : 0x100;
    memset(f->mine, 0, VALUES);
    f->replay = true;
    for (uint32_t v = 0; v < end && count <= limit; v += step) {
        if (!test_passes(test, v) || !run_path(&s, f, SOURCE(from), v) || !s.taken) continue;
        uint32_t at = s.reg[IR_EIP].number & 0xffff;
        count += !f->mine[at];
        f->mine[at] = 1;
    }
    f->replay = false;
    return count <= limit;
}

static bool read_path(Search *f, bool *bounded)
{
    static State s;
    memset(f->mine, 0, VALUES);
    if (!run_path(&s, f, 0, 0)) return false;
    if (s.dead) return true;
    int from = value_origin(&s.reg[IR_EIP], 4);
    if (from == FREE) {
        f->mine[s.reg[IR_EIP].number & 0xffff] = 1;
        return true;
    }
    if (from == MIXED || !run_path(&s, f, SOURCE(from), 0) || !s.limited) return false;
    *bounded = replay(f, from, s.mask | (from & 15), s.limit, &s.test);
    return *bounded;
}

static const Known *lookup_path(Search *f)
{
    Step step[DEPTH];
    uint64_t hash = steps(f, step);
    size_t size = (size_t)f->length * sizeof *step;
    for (const Known *k = known[hash % KNOWN]; k; k = k->more)
        if (k->hash == hash && k->length == f->length && !memcmp(k->step, step, size)) return k;
    Known *k = calloc(1, sizeof *k);
    if (!k || !(k->step = malloc(size))) abort();
    memcpy(k->step, step, size);
    k->hash = hash;
    k->length = f->length;
    k->good = read_path(f, &k->bounded);
    for (uint32_t i = 0; k->good && i < VALUES; i++) k->count += f->mine[i];
    k->used = malloc(((size_t)k->count + 1) * sizeof *k->used);
    if (!k->used) abort();
    for (int i = 0, n = 0; n < k->count; i++) if (f->mine[i]) k->used[n++] = (uint16_t)i;
    k->more = known[hash % KNOWN];
    return known[hash % KNOWN] = k;
}

static bool read_index(Search *f)
{
    const Known *k = lookup_path(f);
    for (int i = 0; i < k->count; i++) f->used[k->used[i]] = 1;
    f->bounded |= k->bounded;
    return k->good;
}

static bool search(Search *f)
{
    if (++f->paths > PATHS) return false;
    if (f->length > 1 && read_index(f)) return true;
    int block = f->path[f->length - 1];
    if (f->length == DEPTH || f->open[block] & UNKNOWN || f->first[block] == f->first[block + 1]) return false;
    for (int i = f->first[block]; i < f->first[block + 1]; i++) {
        const Edge *e = &f->edge[i];
        if (e->end == f->ir->block[e->from].nop) return false;
        for (int j = 0; j < f->length; j++) if (f->path[j] == e->from) return false;
        f->path[f->length] = e->from;
        f->back[f->length] = e->returns;
        f->exit[f->length++] = e->end;
        bool ok = search(f);
        f->length--;
        if (!ok) return false;
    }
    return true;
}

static int by_target(const void *a, const void *b)
{
    const Edge *x = a, *y = b;
    return x->to != y->to ? (x->to > y->to) - (x->to < y->to) : (x->from > y->from) - (x->from < y->from);
}

static void find_edges(Search *f)
{
    const Ir *ir = f->ir;
    int count = 0, room = 0;
    for (int i = 0, jumps; i < ir->nblock; i++) {
        qgen_jumps(ir, i, &jumps);
        room += jumps + 1;
    }
    f->edge = malloc((size_t)room * sizeof *f->edge + 1);
    f->first = calloc((size_t)ir->nblock + 2, sizeof *f->first);
    if (!f->edge || !f->first) abort();
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        bool returns = qgen_returns(ir, f->calls, i);
        int next = returns ? qgen_find(ir, b->next) : -1;
        if (next >= 0) f->edge[count++] = (Edge){ i, next, b->nop - 1, true };
        int jumps;
        const QgenJump *jump = qgen_jumps(ir, i, &jumps);
        for (int j = 0; j < jumps && !returns; j++) {
            int to = qgen_find(ir, jump[j].key), end = exit_to(b, jump, jumps, jump[j].key);
            if (to >= 0 && end >= jump[j].op) f->edge[count++] = (Edge){ i, to, end, false };
        }
    }
    qsort(f->edge, (size_t)count, sizeof *f->edge, by_target);
    for (int i = 0; i < count; i++) f->first[f->edge[i].to + 1]++;
    for (int i = 0; i < ir->nblock; i++) f->first[i + 1] += f->first[i];
}

void qgen_tables(const Ir *ir, const uint8_t *calls, uint8_t *open, void (*found)(const Ir *ir, int block, const uint8_t *used))
{
    static uint8_t used[VALUES], mine[VALUES];
    static State s;
    Search f = { .ir = ir, .calls = calls, .open = open, .used = used, .mine = mine };
    qgen_open(ir, calls, open);
    find_edges(&f);
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        if (b->kind != IR_CODE || !b->nop || b->op[b->nop - 1].code != IR_OP_LEAVE) continue;
        f.path[0] = i;
        f.exit[0] = b->nop - 1;
        f.length = 1;
        if (!run_path(&s, &f, 0, 0)) continue;
        memset(used, 0, VALUES);
        f.paths = 0;
        f.bounded = false;
        if (!search(&f) || !f.bounded) continue;
        for (uint32_t at = 0; at + 1 < VALUES; at++) if (used[at]) used[++at] = 0;
        found(ir, i, used);
    }
    free(f.edge);
    free(f.first);
}
