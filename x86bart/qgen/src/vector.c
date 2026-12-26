#include <stdlib.h>
#include <string.h>
#include "value.h"
#include "qgen.h"

#define VECTORS 256
#define ANY_VECTOR (-1)

enum {
    VIDEO_PARAMETERS = 0x1d,
    DISKETTE_PARAMETERS = 0x1e,
    GRAPHICS_FONT = 0x1f,
    FIXED_DISK_0_PARAMETERS = 0x41,
    EGA_FONT = 0x43,
    FIXED_DISK_1_PARAMETERS = 0x46
};

#define LABELS 8

enum { TERMINATE = 0x20, DOS = 0x21 };
enum { DOS_TERMINATE = 0x00, DOS_SET_VECTOR = 0x25, DOS_KEEP = 0x31, DOS_EXIT = 0x4c };

typedef struct {
    Value reg[IR_REGS], env[IR_FIELDS];
    bool reached;
} Entry;

typedef struct {
    int block, vector;
    bool segment;
    Value value;
} Write;

typedef struct {
    const Ir *ir;
    const uint8_t *calls, *open;
    Entry *entry;
    uint8_t *queued;
    int *queue, head, count;
    Write *write;
    int writes, room;
} Flow;

static bool meet(Value *a, const Value *b)
{
    Value old = *a;
    if (a->kind != b->kind || a->kind == BASE) *a = value_mixed();
    else
        for (int i = 0; i < 4; i++)
            if (a->from[i] || b->from[i] || ((a->number ^ b->number) >> 8 * i & 0xff)) {
                a->number &= ~(0xffu << 8 * i);
                a->from[i] = MIXED;
                a->copy[i] = 0;
            }
    return memcmp(&old, a, sizeof old) != 0;
}

static Value settled(Value v)
{
    Value same = v;
    meet(&same, &v);
    return same;
}

static void enter(Entry *e)
{
    for (int i = 0; i < IR_REGS; i++) e->reg[i] = value_mixed();
    for (int i = 0; i < IR_FIELDS; i++) e->env[i] = value_mixed();
    e->reg[IR_CS_BASE] = (Value){ .kind = CODE };
    e->env[IR_SEL1] = (Value){ .kind = SELF };
    e->reached = true;
}

int qgen_find(const Ir *ir, uint32_t key)
{
    int a = 0, b = ir->nblock - 1;
    while (a <= b) {
        int m = (a + b) / 2;
        if (ir->block[m].key == key) return m;
        if (ir->block[m].key < key) a = m + 1; else b = m - 1;
    }
    return -1;
}

static void queue(Flow *f, int block)
{
    if (f->queued[block]) return;
    f->queued[block] = 1;
    f->queue[(f->head + f->count++) % f->ir->nblock] = block;
}

static void leave_to(Flow *f, const State *s, uint32_t from, uint32_t key)
{
    int to = qgen_find(f->ir, key);
    if (to < 0 || f->open[to] || from >> 16 != key >> 16) return;
    Entry *e = &f->entry[to];
    bool changed = !e->reached;
    for (int i = 0; i < IR_REGS + IR_FIELDS; i++) {
        Value v = settled(i < IR_REGS ? s->reg[i] : s->env[i - IR_REGS]);
        Value *into = i < IR_REGS ? &e->reg[i] : &e->env[i - IR_REGS];
        if (e->reached) changed |= meet(into, &v);
        else *into = v;
    }
    e->reached = true;
    if (changed) queue(f, to);
}

static void forget(State *s)
{
    for (int i = 0; i < IR_REGS; i++) s->reg[i] = value_mixed();
    for (int i = 0; i < IR_FIELDS; i++) s->env[i] = value_mixed();
    for (int i = 0; i < IR_MAX_TEMPS; i++) s->temp[i] = value_mixed();
}

static void merge(State *a, const State *b)
{
    for (int i = 0; i < IR_REGS; i++) meet(&a->reg[i], &b->reg[i]);
    for (int i = 0; i < IR_FIELDS; i++) meet(&a->env[i], &b->env[i]);
    for (int i = 0; i < IR_MAX_TEMPS; i++) meet(&a->temp[i], &b->temp[i]);
}

static void note(Flow *f, const State *s, int block, const IrOp *op)
{
    Value at = value_get(s, &op->args[2]);
    if (op->args[3].value != 16 || at.kind || value_depends(&at, 4) || at.number >= 4 * VECTORS || at.number & 1) return;
    if (f->writes == f->room) {
        f->room = f->room ? 2 * f->room : 64;
        f->write = realloc(f->write, (size_t)f->room * sizeof *f->write);
        if (!f->write) abort();
    }
    f->write[f->writes++] = (Write){ .block = block, .vector = (int)at.number / 4, .segment = at.number & 2,
                                     .value = value_get(s, &op->args[1]) };
}

static void flow(Flow *f, int block, bool noting)
{
    static State s, saved[LABELS];
    int label[LABELS], labels = 0;
    const IrBlock *b = &f->ir->block[block];
    bool live = true;
    memset(&s, 0, sizeof s);
    memcpy(s.reg, f->entry[block].reg, sizeof s.reg);
    memcpy(s.env, f->entry[block].env, sizeof s.env);
    for (int i = 0; i < b->nop; i++) {
        const IrOp *op = &b->op[i];
        int slot;
        switch (op->code) {
        case IR_OP_LABEL:
            for (slot = 0; slot < labels && label[slot] != (int)op->args[0].value; slot++) { }
            if (slot == labels) forget(&s);
            else if (live) merge(&s, &saved[slot]);
            else s = saved[slot];
            live = true;
            break;
        case IR_OP_BR: case IR_OP_BRCOND: {
            int to = (int)op->args[op->code == IR_OP_BR ? 0 : 4].value;
            for (slot = 0; slot < labels && label[slot] != to; slot++) { }
            if (slot < labels) merge(&saved[slot], &s);
            else if (labels < LABELS) {
                label[labels] = to;
                saved[labels++] = s;
            }
            live &= op->code == IR_OP_BRCOND;
            break; }
        case IR_OP_JUMP:
            if (!f->calls[block] && !noting) leave_to(f, &s, b->key, (uint32_t)op->args[0].value);
            live = false;
            break;
        case IR_OP_LEAVE: live = false; break;
        case IR_OP_STORE:
            if (noting && live) note(f, &s, block, op);
            break;
        default: value_step(&s, op);
        }
    }
}

static bool points_to_data(int vector)
{
    switch (vector) {
    case VIDEO_PARAMETERS: case DISKETTE_PARAMETERS: case GRAPHICS_FONT:
    case FIXED_DISK_0_PARAMETERS: case EGA_FONT: case FIXED_DISK_1_PARAMETERS:
        return true;
    default: return false;
    }
}

static bool known(const Value *v) { return v->kind == SELF || (v->kind == NUMBER && !value_depends(v, 2)); }

bool qgen_returns(const Ir *ir, const uint8_t *calls, int block)
{
    const IrBlock *b = &ir->block[block];
    return calls[block] == CALLS || b->kind == IR_INTERP || (calls[block] != ENDS && b->nop && b->op[0].code == IR_OP_NATIVE_INT);
}

void qgen_open(const Ir *ir, const uint8_t *calls, uint8_t *open)
{
    uint8_t *joined = calloc((size_t)ir->nblock + 1, 1);
    if (!joined) abort();
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        bool returns = qgen_returns(ir, calls, i);
        int next = returns ? qgen_find(ir, b->next) : -1;
        if (next >= 0) open[next] |= b->kind == IR_INTERP ? UNKNOWN : RETURNED;
        for (int j = 0; j < b->nop; j++) {
            if (b->op[j].code != IR_OP_JUMP) continue;
            uint32_t key = (uint32_t)b->op[j].args[0].value;
            int to = qgen_find(ir, key);
            if (to < 0) continue;
            if (calls[i] || key >> 16 != b->key >> 16) open[to] |= UNKNOWN;
            joined[to] = 1;
        }
    }
    for (int i = 0; i < ir->nblock; i++) if (!joined[i] && !open[i]) open[i] = UNKNOWN;
    free(joined);
}

static void solve(Flow *f)
{
    const Ir *ir = f->ir;
    for (int i = 0; i < ir->nblock; i++)
        if (f->open[i]) {
            enter(&f->entry[i]);
            queue(f, i);
        }
    while (f->count) {
        int block = f->queue[f->head];
        f->head = (f->head + 1) % ir->nblock;
        f->count--;
        f->queued[block] = 0;
        flow(f, block, false);
    }
    for (int i = 0; i < ir->nblock; i++) if (f->entry[i].reached) flow(f, i, true);
}

static Flow follow(const Ir *ir, const uint8_t *calls, uint8_t *open)
{
    size_t n = (size_t)ir->nblock + 1;
    Flow f = { .ir = ir, .calls = calls, .open = open, .entry = calloc(n, sizeof(Entry)), .queued = calloc(n, 1),
               .queue = calloc(n, sizeof(int)) };
    if (!f.entry || !f.queued || !f.queue) abort();
    qgen_open(ir, calls, open);
    solve(&f);
    return f;
}

static void drop(Flow *f)
{
    free(f->write);
    free(f->entry);
    free(f->queued);
    free(f->queue);
}

static int dos_function(const Flow *f, int block)
{
    const IrBlock *b = &f->ir->block[block];
    const Value *eax = &f->entry[block].reg[IR_EAX];
    if (!f->entry[block].reached || !b->nop || b->op[0].code != IR_OP_NATIVE_INT) return -1;
    if (b->op[0].args[0].value == TERMINATE) return DOS_TERMINATE;
    if (b->op[0].args[0].value != DOS || eax->kind != NUMBER || eax->from[1] != FREE) return -1;
    return eax->number >> 8 & 0xff;
}

void qgen_ends(const Ir *ir, const uint8_t *calls, uint8_t *open, void (*end)(uint32_t key))
{
    Flow f = follow(ir, calls, open);
    for (int i = 0; i < ir->nblock; i++)
        switch (dos_function(&f, i)) {
        case DOS_TERMINATE: case DOS_EXIT: case DOS_KEEP: end(ir->block[i].key);
        }
    drop(&f);
}

static void install(int vector, const Value *segment, const Value *offset, uint32_t code, void (*start)(uint32_t key))
{
    if (offset->kind != NUMBER || !known(offset) || points_to_data(vector)) return;
    uint32_t cs = known(segment) && segment->kind == NUMBER ? segment->number & 0xffff : code >> 16;
    start(cs << 16 | (offset->number & 0xffff));
}

static void read_stores(const Flow *f, void (*start)(uint32_t key))
{
    Value unknown = value_mixed();
    for (int i = 0; i < f->writes; i++) {
        const Write *offset = &f->write[i];
        uint32_t code = f->ir->block[offset->block].key;
        if (offset->segment) continue;
        bool found = false;
        for (int j = 0; j < f->writes; j++) {
            const Write *w = &f->write[j];
            if (!w->segment || w->block != offset->block || w->vector != offset->vector || !known(&w->value)) continue;
            found = true;
            install(offset->vector, &w->value, &offset->value, code, start);
        }
        if (!found) install(offset->vector, &unknown, &offset->value, code, start);
    }
}

static void read_dos(const Flow *f, void (*start)(uint32_t key))
{
    for (int i = 0; i < f->ir->nblock; i++) {
        if (dos_function(f, i) != DOS_SET_VECTOR) continue;
        const Entry *e = &f->entry[i];
        const Value *eax = &e->reg[IR_EAX];
        install(eax->from[0] == FREE ? (int)(eax->number & 0xff) : ANY_VECTOR, &e->env[IR_SEL3], &e->reg[IR_EDX], f->ir->block[i].key, start);
    }
}

void qgen_vectors(const Ir *ir, const uint8_t *calls, uint8_t *open, void (*start)(uint32_t key))
{
    Flow f = follow(ir, calls, open);
    read_stores(&f, start);
    read_dos(&f, start);
    drop(&f);
}
