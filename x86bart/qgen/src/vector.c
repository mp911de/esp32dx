#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "../../runtime/aot_system.h"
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

enum { TERMINATE = 0x20, DOS = 0x21, INT_DOS_KEEP = 0x27 };
enum { DOS_TERMINATE = 0x00, DOS_SET_VECTOR = 0x25, DOS_KEEP = 0x31, DOS_EXIT = 0x4c };

enum { PLACES = IR_REGS + IR_FIELDS };

typedef struct {
    uint32_t number;
    uint16_t kind, mixed;
} Packed;

typedef struct {
    Packed at[PLACES];
    bool reached;
} Entry;

typedef struct {
    int block, visit, order, vector;
    bool segment;
    Value value;
} Write;

typedef struct {
    uint32_t key;
    bool sure;
    Packed at[PLACES];
} Leave;

typedef bool (*ReadWord)(uint32_t key, uint16_t *value);

typedef struct {
    const IrOp *op;
    Packed at[PLACES];
    Leave *leave;
    Write *write;
    QgenJump *jump;
    int temp, jumps, jump_room, leaves, writes, leave_room, write_room;
    bool done;
} Block;

typedef struct {
    const Ir *ir;
    const uint8_t *calls, *open;
    Entry *entry;
    uint8_t *queued;
    int *queue, *seen, head, count, visit;
    Write *write;
    int writes, room;
} Flow;

static bool merge_value(Value *a, const Value *b)
{
    static const Value mixed = { .from = { MIXED, MIXED, MIXED, MIXED } };
    if (!memcmp(a, &mixed, sizeof mixed)) return false;
    Value old = *a;
    if (a->kind != b->kind || a->kind == BASE) *a = value_mixed();
    else
        for (int i = 0; i < 4; i++)
            if (a->from[i] || b->from[i] || ((a->number ^ b->number) >> 8 * i & 0xff)) {
                a->number &= ~(0xffu << 8 * i);
                a->from[i] = MIXED;
                a->copy[i] = 0;
                a->sum = 0;
            }
    return memcmp(&old, a, sizeof old) != 0;
}

static Packed pack(const Value *v)
{
    if (v->kind == BASE) return (Packed){ .mixed = 15 };
    Packed f = { .number = v->number, .kind = (uint16_t)v->kind };
    for (int i = 0; i < 4; i++)
        if (v->from[i]) {
            f.number &= ~(0xffu << 8 * i);
            f.mixed |= (uint16_t)(1 << i);
        }
    return f;
}

static Value unpack(Packed f)
{
    Value v = { .number = f.number, .kind = f.kind };
    for (int i = 0; i < 4; i++) if (f.mixed >> i & 1) v.from[i] = MIXED;
    return v;
}

static bool merge_packed(Packed *a, Packed b)
{
    if (!memcmp(a, &b, sizeof b)) return false;
    Packed old = *a;
    if (a->kind != b.kind) *a = (Packed){ .mixed = 15 };
    else {
        a->mixed |= b.mixed;
        for (int i = 0; i < 4; i++) {
            if ((a->number ^ b.number) >> 8 * i & 0xff) a->mixed |= (uint16_t)(1 << i);
            if (a->mixed >> i & 1) a->number &= ~(0xffu << 8 * i);
        }
    }
    return memcmp(&old, a, sizeof old) != 0;
}

static void open_entry(Entry *e)
{
    for (int i = 0; i < PLACES; i++) e->at[i] = (Packed){ .mixed = 15 };
    e->at[IR_CS_BASE] = (Packed){ .kind = CODE };
    e->at[IR_REGS + IR_SEL1] = (Packed){ .kind = SELF };
    e->reached = true;
}

static int *place, *cached_block, places, place_room;

static unsigned hash_key(uint32_t key) { return (key ^ key >> 15) * 2654435761u >> 7; }

int qgen_find(const Ir *ir, uint32_t key)
{
    for (unsigned at = hash_key(key);; at++) {
        int i = place[at & (unsigned)(places - 1)] - 1;
        if (i < 0 || ir->block[i].key == key) return i;
    }
}

static void queue(Flow *f, int block)
{
    if (f->queued[block]) return;
    f->queued[block] = 1;
    f->queue[(f->head + f->count++) % f->ir->nblock] = block;
}

static void leave_to(Flow *f, const Leave *leave, uint32_t from)
{
    if (from >> 16 != leave->key >> 16) return;
    int to = qgen_find(f->ir, leave->key);
    if (to < 0 || f->open[to]) return;
    Entry *e = &f->entry[to];
    bool changed = !e->reached;
    if (!e->reached) memcpy(e->at, leave->at, sizeof e->at);
    else for (int i = 0; i < PLACES; i++) changed |= merge_packed(&e->at[i], leave->at[i]);
    e->reached = true;
    if (changed) queue(f, to);
}

static int count_temps(const IrBlock *b)
{
    uint64_t count = 0;
    for (int i = 0; i < b->nop; i++)
        for (const IrArg *a = b->op[i].args; a < b->op[i].args + IR_MAX_ARGS && a->kind != IR_ARG_NONE; a++)
            if (a->kind == IR_ARG_TEMP && a->value >= count) count = a->value + 1;
    return count < IR_MAX_TEMPS ? (int)count : IR_MAX_TEMPS;
}

static Block *blocks;
static int *slot, nblocks, slots;

static int *find_slot(const IrOp *op)
{
    unsigned i = (unsigned)((uintptr_t)op >> 4) * 2654435761u;
    for (;; i++) {
        int *at = &slot[i & (unsigned)(slots - 1)];
        if (!*at || blocks[*at - 1].op == op) return at;
    }
}

static void *grow(void *list, int count, int *room, size_t size)
{
    if (count < *room) return list;
    *room = *room ? 2 * *room : 2;
    list = realloc(list, (size_t)*room * size);
    if (!list) abort();
    return list;
}

static void copy(State *a, const State *b, int temp)
{
    memcpy(a, b, offsetof(State, temp) + (size_t)temp * sizeof *a->temp);
    memcpy(a->cell, b->cell, (size_t)b->cells * sizeof *a->cell);
    memcpy(&a->cells, &b->cells, sizeof *a - offsetof(State, cells));
}

static void forget(State *s, int temp)
{
    for (int i = 0; i < IR_REGS; i++) s->reg[i] = value_mixed();
    for (int i = 0; i < IR_FIELDS; i++) s->env[i] = value_mixed();
    for (int i = 0; i < temp; i++) s->temp[i] = value_mixed();
}

static void merge(State *a, const State *b, int temp)
{
    for (int i = 0; i < IR_REGS; i++) merge_value(&a->reg[i], &b->reg[i]);
    for (int i = 0; i < IR_FIELDS; i++) merge_value(&a->env[i], &b->env[i]);
    for (int i = 0; i < temp; i++) merge_value(&a->temp[i], &b->temp[i]);
}

static int cache_block(const IrBlock *b)
{
    if (2 * (nblocks + 1) > slots) {
        slots = slots ? 2 * slots : 4096;
        free(slot);
        slot = calloc((size_t)slots, sizeof *slot);
        blocks = realloc(blocks, (size_t)slots / 2 * sizeof *blocks);
        if (!slot || !blocks) abort();
        for (int i = 0; i < nblocks; i++) *find_slot(blocks[i].op) = i + 1;
    }
    int *at = find_slot(b->op);
    if (!*at) {
        Block *k = &blocks[nblocks++];
        *k = (Block){ .op = b->op, .temp = count_temps(b) };
        *at = nblocks;
        for (int i = 0; i < b->nop; i++) {
            if (b->op[i].code != IR_OP_JUMP) continue;
            k->jump = grow(k->jump, k->jumps, &k->jump_room, sizeof *k->jump);
            k->jump[k->jumps++] = (QgenJump){ (uint32_t)b->op[i].args[0].value, i };
        }
    }
    return *at - 1;
}

void qgen_index(const Ir *ir)
{
    int size = 1024;
    while (size < 2 * ir->nblock) size *= 2;
    if (size > place_room) {
        place_room = size;
        free(place);
        free(cached_block);
        place = malloc((size_t)size * sizeof *place);
        cached_block = malloc((size_t)size * sizeof *cached_block);
        if (!place || !cached_block) abort();
    }
    places = size;
    memset(place, 0, (size_t)places * sizeof *place);
    for (int i = 0; i < ir->nblock; i++) {
        unsigned at = hash_key(ir->block[i].key);
        while (place[at & (unsigned)(places - 1)]) at++;
        place[at & (unsigned)(places - 1)] = i + 1;
        cached_block[i] = ir->block[i].nop ? cache_block(&ir->block[i]) : -1;
    }
}

const QgenJump *qgen_jumps(const Ir *ir, int block, int *count)
{
    bool any = ir->block[block].nop;
    *count = any ? blocks[cached_block[block]].jumps : 0;
    return any ? blocks[cached_block[block]].jump : NULL;
}

void qgen_forget(void)
{
    qgen_tables_forget();
    for (int i = 0; i < nblocks; i++) {
        free(blocks[i].leave);
        free(blocks[i].write);
        free(blocks[i].jump);
    }
    free(blocks);
    free(slot);
    free(place);
    free(cached_block);
    blocks = NULL;
    slot = place = cached_block = NULL;
    nblocks = slots = places = place_room = 0;
}

static void record_write(Block *k, const State *s, const IrOp *op)
{
    Value at = state_get(s, &op->args[2]);
    if (op->args[3].value != 16 || at.kind || value_origin(&at, 4) || at.number >= 4 * VECTORS || at.number & 1) return;
    k->write = grow(k->write, k->writes, &k->write_room, sizeof *k->write);
    k->write[k->writes++] = (Write){ .vector = (int)at.number / 4, .segment = at.number & 2, .value = state_get(s, &op->args[1]) };
}

static void record_exit(Block *k, const State *s, uint32_t key, bool sure)
{
    k->leave = grow(k->leave, k->leaves, &k->leave_room, sizeof *k->leave);
    Leave *to = &k->leave[k->leaves++];
    to->key = key;
    to->sure = sure;
    for (int i = 0; i < PLACES; i++) to->at[i] = pack(i < IR_REGS ? &s->reg[i] : &s->env[i - IR_REGS]);
}

static bool branch_is_decided(const State *s, const IrOp *op, bool *taken)
{
    Value a = state_get(s, &op->args[2]), b = state_get(s, &op->args[3]);
    if (op->args[0].value != 32 || a.kind || b.kind || value_origin(&a, 4) || value_origin(&b, 4)) return false;
    *taken = ir_condition_holds(op->args[1].value, a.number, b.number);
    return true;
}

static void fold_code_word_load(State *s, const IrOp *op, uint32_t key, ReadWord word)
{
    for (int i = 0; i <= IR_SEL5; i++) if (s->env[i].kind == SELF) s->reg[IR_ES_BASE + i] = (Value){ .kind = CODE };
    if (op->code != IR_OP_LOAD || op->args[1].kind != IR_ARG_TEMP || op->args[1].value >= IR_MAX_TEMPS) return;
    Value *to = &s->temp[op->args[1].value];
    uint16_t value;
    if (to->kind != ENTRY) return;
    if (!value_origin(to, 4) && to->number < 0xffff && word((key & 0xffff0000u) | to->number, &value)) *to = (Value){ .number = value };
    else *to = value_mixed();
}

static void run_block(Block *k, const IrBlock *b, ReadWord word)
{
    static State s, saved[LABELS];
    int label[LABELS], labels = 0, temp = k->temp;
    bool came[LABELS], live = true, sure = true;
    memset(s.temp, 0, (size_t)temp * sizeof *s.temp);
    memset(&s.cells, 0, sizeof s - offsetof(State, cells));
    for (int i = 0; i < PLACES; i++) *(i < IR_REGS ? &s.reg[i] : &s.env[i - IR_REGS]) = unpack(k->at[i]);
    k->leaves = k->writes = 0;
    for (int i = 0; i < b->nop; i++) {
        const IrOp *op = &b->op[i];
        int slot;
        switch (op->code) {
        case IR_OP_LABEL:
            for (slot = 0; slot < labels && label[slot] != (int)op->args[0].value; slot++) { }
            if (slot == labels) forget(&s, temp);
            else if (!came[slot]) break;
            else if (live) merge(&s, &saved[slot], temp);
            else copy(&s, &saved[slot], temp);
            live = true;
            break;
        case IR_OP_BR: case IR_OP_BRCOND: {
            int to = (int)op->args[op->code == IR_OP_BR ? 0 : 4].value;
            bool taken = true, decided = op->code == IR_OP_BR || (word && branch_is_decided(&s, op, &taken));
            if (!live) break;
            sure &= decided;
            for (slot = 0; slot < labels && label[slot] != to; slot++) { }
            if (slot == labels && labels < LABELS) {
                label[labels] = to;
                came[labels++] = false;
            }
            if (slot < labels && taken) {
                if (came[slot]) merge(&saved[slot], &s, temp);
                else copy(&saved[slot], &s, temp);
                came[slot] = true;
            }
            live = !decided || !taken;
            break; }
        case IR_OP_JUMP:
            if (live) record_exit(k, &s, (uint32_t)op->args[0].value, sure);
            live = false;
            break;
        case IR_OP_LEAVE: live = false; break;
        case IR_OP_STORE:
            if (live) record_write(k, &s, op);
            break;
        default:
            state_step(&s, op);
            if (word) fold_code_word_load(&s, op, b->key, word);
        }
    }
}

static void visit(Flow *f, int block)
{
    const IrBlock *b = &f->ir->block[block];
    f->seen[block] = ++f->visit;
    if (!b->nop) return;
    Block *k = &blocks[cached_block[block]];
    const Packed *at = f->entry[block].at;
    if (!k->done || memcmp(k->at, at, sizeof k->at)) {
        memcpy(k->at, at, sizeof k->at);
        run_block(k, b, NULL);
        k->done = true;
    }
    for (int i = 0; i < k->leaves && !f->calls[block]; i++) leave_to(f, &k->leave[i], b->key);
    for (int i = 0; i < k->writes; i++) {
        f->write = grow(f->write, f->writes, &f->room, sizeof *f->write);
        Write *w = &f->write[f->writes];
        *w = k->write[i];
        w->block = block;
        w->visit = f->visit;
        w->order = f->writes++;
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

static bool known(const Value *v) { return v->kind == SELF || (v->kind == NUMBER && !value_origin(v, 2)); }

bool qgen_returns(const Ir *ir, const uint8_t *calls, int block)
{
    const IrBlock *b = &ir->block[block];
    return calls[block] == CALLS || b->kind == IR_INTERP || (calls[block] != ENDS && b->nop && b->op[0].code == IR_OP_NATIVE_INT);
}

void qgen_mark_open(const Ir *ir, const uint8_t *calls, uint8_t *open)
{
    uint8_t *joined = calloc((size_t)ir->nblock + 1, 1);
    if (!joined) abort();
    for (int i = 0; i < ir->nblock; i++) {
        const IrBlock *b = &ir->block[i];
        bool returns = qgen_returns(ir, calls, i);
        int next = returns ? qgen_find(ir, b->next) : -1;
        if (next >= 0) open[next] |= b->kind == IR_INTERP ? UNKNOWN : RETURNED;
        int jumps;
        const QgenJump *jump = qgen_jumps(ir, i, &jumps);
        for (int j = 0; j < jumps; j++) {
            uint32_t key = jump[j].key;
            int to = qgen_find(ir, key);
            if (to < 0) continue;
            if (calls[i] || key >> 16 != b->key >> 16) open[to] |= UNKNOWN;
            joined[to] = 1;
        }
    }
    for (int i = 0; i < ir->nblock; i++) if (!joined[i] && !open[i]) open[i] = UNKNOWN;
    free(joined);
}

static int by_block(const void *a, const void *b)
{
    const Write *x = a, *y = b;
    return x->block != y->block ? x->block - y->block : x->order - y->order;
}

static void solve(Flow *f)
{
    const Ir *ir = f->ir;
    for (int i = 0; i < ir->nblock; i++)
        if (f->open[i]) {
            open_entry(&f->entry[i]);
            queue(f, i);
        }
    while (f->count) {
        int block = f->queue[f->head];
        f->head = (f->head + 1) % ir->nblock;
        f->count--;
        f->queued[block] = 0;
        visit(f, block);
    }
    int kept = 0;
    for (int i = 0; i < f->writes; i++)
        if (f->write[i].visit == f->seen[f->write[i].block]) f->write[kept++] = f->write[i];
    f->writes = kept;
    if (kept) qsort(f->write, (size_t)kept, sizeof *f->write, by_block);
}

static void drop(Flow *f)
{
    free(f->write);
    free(f->entry);
    free(f->queued);
    free(f->queue);
    free(f->seen);
}

static Flow analyze(const Ir *ir, const uint8_t *calls, uint8_t *open)
{
    size_t n = (size_t)ir->nblock + 1;
    Flow f = { .ir = ir, .calls = calls, .open = open, .entry = calloc(n, sizeof(Entry)), .queued = calloc(n, 1),
               .queue = calloc(n, sizeof(int)), .seen = calloc(n, sizeof(int)) };
    if (!f.entry || !f.queued || !f.queue || !f.seen) abort();
    qgen_mark_open(ir, calls, open);
    solve(&f);
    return f;
}

static int block_int_vector(const IrBlock *b)
{
    int at = 0;
    while (at < b->nop && b->op[at].code == IR_OP_INSN) at++;
    if (at == b->nop) return -1;
    const IrOp *op = &b->op[at];
    if (op->code == IR_OP_NATIVE_INT) return (int)op->args[0].value;
    return op->code == IR_OP_SYSTEM && op->args[0].value == AOT_SYSTEM_INT ? (int)op->args[1].value : -1;
}

static int dos_function(const Flow *f, int block)
{
    const int vector = block_int_vector(&f->ir->block[block]);
    Value entry = unpack(f->entry[block].at[IR_EAX]);
    const Value *eax = &entry;
    if (!f->entry[block].reached) return -1;
    if (vector == TERMINATE) return DOS_TERMINATE;
    if (vector == INT_DOS_KEEP) return DOS_KEEP;
    if (vector != DOS || eax->kind != NUMBER || eax->from[1] != FREE) return -1;
    return eax->number >> 8 & 0xff;
}

void qgen_ends(const Ir *ir, const uint8_t *calls, uint8_t *open, void (*end)(uint32_t key))
{
    Flow f = analyze(ir, calls, open);
    for (int i = 0; i < ir->nblock; i++)
        if (ir->block[i].nop && ir->block[i].op[0].code == IR_OP_NATIVE_INT) switch (dos_function(&f, i)) {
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
        const Packed *at = f->entry[i].at;
        Value eax = unpack(at[IR_EAX]), segment = unpack(at[IR_REGS + IR_SEL3]), offset = unpack(at[IR_EDX]);
        install(eax.from[0] == FREE ? (int)(eax.number & 0xff) : ANY_VECTOR, &segment, &offset, f->ir->block[i].key, start);
    }
}

enum { STEPS = 4096 };

typedef struct {
    int block;
    Packed at[PLACES];
} Step;

typedef struct {
    Step *step;
    uint64_t *seen;
    Block run;
    int steps, room;
    size_t count, size;
} Walk;

static bool first_visit(Walk *w, const Step *step)
{
    uint64_t hash = 14695981039346656037u ^ (uint64_t)step->block;
    for (int i = 0; i < PLACES; i++)
        hash = (hash * 1099511628211u ^ step->at[i].number) * 1099511628211u ^ ((uint64_t)step->at[i].kind << 16 | step->at[i].mixed);
    hash |= !hash;
    if (2 * (w->count + 1) > w->size) {
        uint64_t *old = w->seen;
        size_t size = w->size;
        w->size = size ? 2 * size : STEPS;
        w->seen = calloc(w->size, sizeof *w->seen);
        if (!w->seen) abort();
        for (size_t i = 0; i < size; i++) {
            size_t at = old[i] >> 20;
            if (!old[i]) continue;
            while (w->seen[at & (w->size - 1)]) at++;
            w->seen[at & (w->size - 1)] = old[i];
        }
        free(old);
    }
    size_t at = hash >> 20;
    for (; w->seen[at & (w->size - 1)]; at++) if (w->seen[at & (w->size - 1)] == hash) return false;
    w->seen[at & (w->size - 1)] = hash;
    w->count++;
    return true;
}

static void add_step(Walk *w, int block, const Packed *at)
{
    w->step = grow(w->step, w->steps, &w->room, sizeof *w->step);
    w->step[w->steps].block = block;
    memcpy(w->step[w->steps].at, at, sizeof w->step->at);
    if (first_visit(w, &w->step[w->steps])) w->steps++;
}

static uint8_t *lead_to_unknown_handler(const Flow *f)
{
    const Ir *ir = f->ir;
    uint8_t *leads = calloc((size_t)ir->nblock + 1, 1);
    if (!leads) abort();
    for (int i = 0; i < ir->nblock; i++) {
        const Value offset = unpack(f->entry[i].at[IR_EDX]);
        const int function = dos_function(f, i);
        leads[i] = block_int_vector(&ir->block[i]) == DOS && (function < 0 || (function == DOS_SET_VECTOR && !known(&offset)));
    }
    for (bool more = true; more;) {
        more = false;
        for (int i = ir->nblock - 1; i >= 0; i--) {
            if (leads[i] || f->calls[i]) continue;
            int jumps, next = block_int_vector(&ir->block[i]) == DOS ? qgen_find(ir, ir->block[i].next) : -1;
            const QgenJump *jump = qgen_jumps(ir, i, &jumps);
            leads[i] = next >= 0 && leads[next];
            for (int j = 0; j < jumps && !leads[i]; j++) {
                const int to = jump[j].key >> 16 == ir->block[i].key >> 16 ? qgen_find(ir, jump[j].key) : -1;
                leads[i] = to >= 0 && leads[to];
            }
            more |= leads[i];
        }
    }
    return leads;
}

static void walk_step(const Flow *f, Walk *w, const uint8_t *leads, ReadWord word, void (*start)(uint32_t key))
{
    const Step step = w->step[--w->steps];
    const IrBlock *b = &f->ir->block[step.block];
    if (!b->nop || f->calls[step.block]) return;
    if (block_int_vector(b) >= 0) {
        const Value eax = unpack(step.at[IR_EAX]), segment = unpack(step.at[IR_REGS + IR_SEL3]), offset = unpack(step.at[IR_EDX]);
        if (block_int_vector(b) != DOS || eax.kind != NUMBER || eax.from[1] || (eax.number >> 8 & 0xff) != DOS_SET_VECTOR) return;
        install(eax.from[0] ? ANY_VECTOR : (int)(eax.number & 0xff), &segment, &offset, b->key, start);
        const int next = qgen_find(f->ir, b->next);
        if (next >= 0 && leads[next]) add_step(w, next, step.at);
        return;
    }
    w->run.temp = blocks[cached_block[step.block]].temp;
    memcpy(w->run.at, step.at, sizeof step.at);
    run_block(&w->run, b, word);
    for (int i = 0; i < w->run.leaves; i++) {
        const Leave *leave = &w->run.leave[i];
        const int to = leave->key >> 16 == b->key >> 16 && (leave->sure || leave->key > b->key) ? qgen_find(f->ir, leave->key) : -1;
        if (to >= 0 && leads[to]) add_step(w, to, leave->at);
    }
}

static void walk_to_handlers(const Flow *f, ReadWord word, void (*start)(uint32_t key))
{
    Walk w = { 0 };
    Entry open;
    uint8_t *leads = lead_to_unknown_handler(f);
    open_entry(&open);
    for (int i = 0; i < f->ir->nblock; i++) {
        if (!leads[i] || !f->open[i]) continue;
        w.steps = 0;
        add_step(&w, i, open.at);
        for (int n = 0; w.steps && n < STEPS; n++) walk_step(f, &w, leads, word, start);
    }
    free(leads);
    free(w.step);
    free(w.seen);
    free(w.run.leave);
    free(w.run.write);
}

void qgen_vectors(const Ir *ir, const uint8_t *calls, uint8_t *open, bool (*word)(uint32_t key, uint16_t *value), void (*start)(uint32_t key))
{
    Flow f = analyze(ir, calls, open);
    read_stores(&f, start);
    read_dos(&f, start);
    walk_to_handlers(&f, word, start);
    drop(&f);
}
