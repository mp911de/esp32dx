#include <stdlib.h>
#include <string.h>
#include "direct-internal.h"

enum { FAST_BYTES = 4500, SHORT_CALL = 2, LONG_CALL = 4 };

typedef struct {
    int item, bytes, next;
    Val value[MAX_PARAMS];
} User;

typedef struct {
    Shape shape;
    Code code;
    int first, last, call, rank;
    long uses, saved;
} Pattern;

typedef struct {
    long gain;
    int pattern;
} Bid;

typedef struct {
    int *slot, size;
} Table;

static Item *item;
static int nitem, roomitem;
static Pattern *pattern;
static int npattern, roompattern;
static User *user;
static int nuser, roomuser;
static int *cost, *chosen, *owner;
static Bid *heap;
static int nheap;
static Op *draft;
static int roomdraft;

int param_bytes(int kind) { return kind == P_BYTE ? 1 : kind == P_WORD ? 4 : 2; }

static void *grow(void *old, int *room, size_t size)
{
    const int was = *room;
    *room = was * 2 + 1024;
    return xrealloc(was ? old : NULL, (size_t)*room * size);
}

static uint32_t hash(const Shape *s)
{
    uint32_t h = 2166136261u;
    const uint8_t *at = (const uint8_t *)s->op;
    for (size_t i = 0; i < (size_t)s->n * sizeof(Op); i++) h = (h ^ at[i]) * 16777619u;
    for (int i = 0; i < s->params; i++) h = (h ^ s->param[i]) * 16777619u;
    return h ^ h >> 15;
}

static bool equal(const Shape *a, const Shape *b)
{
    return a->n == b->n && a->params == b->params && !memcmp(a->param, b->param, sizeof a->param) && !memcmp(a->op, b->op, (size_t)a->n * sizeof(Op));
}

static int *find(Table *t, const Shape *s, const void *rows, size_t stride, int n)
{
    if (4 * n >= 3 * t->size) {
        Table more = { .size = t->size ? 2 * t->size : 4096 };
        more.slot = take((size_t)more.size * sizeof *more.slot);
        for (int i = 0; i < t->size; i++) {
            if (!t->slot[i]) continue;
            uint32_t h = hash((const Shape *)((const char *)rows + (size_t)(t->slot[i] - 1) * stride)) & (uint32_t)(more.size - 1);
            while (more.slot[h]) h = (h + 1) & (uint32_t)(more.size - 1);
            more.slot[h] = t->slot[i];
        }
        *t = more;
    }
    uint32_t h = hash(s) & (uint32_t)(t->size - 1);
    while (t->slot[h] && !equal((const Shape *)((const char *)rows + (size_t)(t->slot[h] - 1) * stride), s)) h = (h + 1) & (uint32_t)(t->size - 1);
    return &t->slot[h];
}

static Op *copy_ops(const Op *op, int n)
{
    while (n > roomdraft) draft = grow(draft, &roomdraft, sizeof *draft);
    return n ? memcpy(draft, op, (size_t)n * sizeof *op) : draft;
}

static void keep_ops(Shape *s)
{
    Op *op = take((size_t)s->n * sizeof *op);
    s->op = memcpy(op, s->op, (size_t)s->n * sizeof *op);
}

Shape canonical(const Ops *ops)
{
    static uint32_t *name;
    static int roomname;
    Op *to = copy_ops(ops->op, ops->n);
    const Shape s = { .op = to, .n = ops->n };
    while (5 * ops->n > roomname) name = grow(name, &roomname, sizeof *name);
    int names = 0;
    for (int i = 0; i < s.n; i++)
        for (int j = -1; j < to[i].n; j++) {
            Val *v = j < 0 ? &to[i].d : &to[i].s[j];
            if (v->kind != V_TEMP) continue;
            int k = 0;
            while (k < names && name[k] != v->v) k++;
            if (k == names) name[names++] = v->v;
            v->v = (uint32_t)k;
        }
    return s;
}

static bool is_shift_count(const Op *o, int j) { return j == 1 && (o->code == O_SHL || o->code == O_SHR || o->code == O_SAR); }
static bool is_constant(Val v) { return v.kind == V_CONST || v.kind == V_SELECTOR || v.kind == V_PARAGRAPH; }

static int kind_of(Val v)
{
    if (v.kind == V_SELECTOR) return P_SELECTOR;
    if (v.kind == V_PARAGRAPH) return P_PARAGRAPH;
    return fits((int32_t)v.v, 16) ? P_SIGNED : v.v < 65536 ? P_UNSIGNED : P_WORD;
}

static void add_pattern(Table *table, int from, const Shape *shape, const Val *value, const uint8_t *kind, int n)
{
    Shape s = { .n = shape->n, .params = n };
    User u = { .item = from, .next = -1 };
    Op *op = copy_ops(shape->op, shape->n);
    s.op = op;
    for (int pass = 0, at = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++) {
            if ((kind[i] == P_BYTE) != pass) continue;
            s.param[at] = kind[i];
            u.value[at] = value[i];
            u.bytes += param_bytes(kind[i]);
            for (int k = 0; k < s.n; k++)
                for (int j = 0; j < op[k].n; j++)
                    if (!is_shift_count(&op[k], j) && same(shape->op[k].s[j], value[i])) op[k].s[j] = (Val){ .kind = V_PARAM, .param = kind[i], .v = (uint32_t)at };
            at++;
        }
    if ((unsigned)u.bytes > 2 * BARTFILE_CONSTANTS) return;
    if (npattern == roompattern) pattern = grow(pattern, &roompattern, sizeof *pattern);
    int *slot = find(table, &s, pattern, sizeof *pattern, npattern);
    if (!*slot) {
        keep_ops(&s);
        const Code code = generate(s.op, s.n, s.param, s.params, true, false);
        pattern[npattern] = (Pattern){ .shape = s, .code = code, .first = -1, .last = -1 };
        *slot = ++npattern;
    }
    Pattern *p = &pattern[*slot - 1];
    if (nuser == roomuser) user = grow(user, &roomuser, sizeof *user);
    user[nuser] = u;
    if (p->last >= 0) user[p->last].next = nuser;
    else p->first = nuser;
    p->last = nuser++;
}

static void add_patterns(Table *table, int from)
{
    const Shape *shape = &item[from].shape;
    Val all[MAX_PARAMS];
    int n = 0;
    for (int i = 0; i < shape->n; i++)
        for (int j = 0; j < shape->op[i].n; j++) {
            const Val v = shape->op[i].s[j];
            bool known = !is_constant(v) || is_shift_count(&shape->op[i], j);
            for (int k = 0; k < n; k++) known |= same(all[k], v);
            if (!known && n < MAX_PARAMS) all[n++] = v;
        }
    add_pattern(table, from, shape, NULL, NULL, 0);
    for (int size = 1; size <= n; size++)
        for (int set = (1 << n) - 1; set; set--) {
            if (__builtin_popcount((unsigned)set) != size) continue;
            Val value[MAX_PARAMS];
            uint8_t kind[MAX_PARAMS];
            int m = 0;
            for (int k = 0; k < n; k++)
                if (set >> (n - 1 - k) & 1) {
                    value[m] = all[k];
                    kind[m++] = (uint8_t)kind_of(all[k]);
                }
            add_pattern(table, from, shape, value, kind, m);
            for (int x = 0; x < m; x++)
                for (int y = x + 1; y < m; y++) {
                    if (value[x].kind != V_CONST || value[y].kind != V_CONST || !fits((int32_t)value[x].v, 8) || !fits((int32_t)value[y].v, 8)) continue;
                    const uint8_t was[] = { kind[x], kind[y] };
                    kind[x] = kind[y] = P_BYTE;
                    add_pattern(table, from, shape, value, kind, m);
                    kind[x] = was[0];
                    kind[y] = was[1];
                }
        }
}

static bool before(Bid a, Bid b) { return a.gain != b.gain ? a.gain > b.gain : a.pattern < b.pattern; }

static void heap_push(Bid b)
{
    int i = nheap++;
    for (; i && before(b, heap[(i - 1) / 2]); i = (i - 1) / 2) heap[i] = heap[(i - 1) / 2];
    heap[i] = b;
}

static Bid heap_pop(void)
{
    const Bid top = heap[0], b = heap[--nheap];
    int i = 0;
    for (int k; (k = 2 * i + 1) < nheap; i = k) {
        if (k + 1 < nheap && before(heap[k + 1], heap[k])) k++;
        if (!before(heap[k], b)) break;
        heap[i] = heap[k];
    }
    heap[i] = b;
    return top;
}

static long gain_of(const Pattern *p, int call)
{
    long gain = 0;
    if (p->code.why) return 0;
    for (int u = p->first; u >= 0; u = user[u].next) {
        const int saves = cost[user[u].item] - call - user[u].bytes;
        if (saves > 0) gain += item[user[u].item].count * saves;
    }
    return gain > 4 ? gain - (p->call ? 0 : p->code.size) : 0;
}

static void choose_greedily(int limit, int call)
{
    nheap = 0;
    for (int i = 0; i < npattern; i++) heap_push((Bid){ gain_of(&pattern[i], call), i });
    for (int n = 0; nheap && n < limit;) {
        const Bid top = heap_pop();
        if (top.gain <= 0) break;
        Pattern *p = &pattern[top.pattern];
        const long gain = gain_of(p, call);
        if (gain <= 0) continue;
        if (nheap && gain < heap[0].gain) {
            heap_push((Bid){ gain, top.pattern });
            continue;
        }
        p->call = call;
        n++;
        for (int u = p->first; u >= 0; u = user[u].next)
            if (call + user[u].bytes < cost[user[u].item]) {
                cost[user[u].item] = call + user[u].bytes;
                chosen[user[u].item] = u;
            }
    }
}

static int most_used(const void *a, const void *b)
{
    const Pattern *x = &pattern[*(const int *)a], *y = &pattern[*(const int *)b];
    return x->uses != y->uses ? (x->uses < y->uses ? 1 : -1) : x->rank - y->rank;
}

static int pattern_of(int from)
{
    return owner[chosen[from]];
}

static bool choose_again(int *order)
{
    int n = 0;
    for (int i = 0; i < npattern; i++) pattern[i].uses = pattern[i].saved = pattern[i].call = 0;
    for (int i = 0; i < nitem; i++) {
        if (chosen[i] < 0) continue;
        Pattern *p = &pattern[pattern_of(i)];
        if (!p->uses) {
            p->rank = n;
            order[n++] = pattern_of(i);
        }
        p->uses += item[i].count;
    }
    qsort(order, (size_t)n, sizeof *order, most_used);
    for (int i = 0; i < n; i++) pattern[order[i]].call = i < SLOTS ? SHORT_CALL : LONG_CALL;
    for (int i = 0; i < nitem; i++) {
        cost[i] = item[i].code.size;
        chosen[i] = -1;
    }
    for (int u = 0; u < nuser; u++) {
        const int call = pattern[owner[u]].call, at = user[u].item;
        if (!call || call + user[u].bytes >= cost[at]) continue;
        cost[at] = call + user[u].bytes;
        chosen[at] = u;
    }
    for (int i = 0; i < nitem; i++) if (chosen[i] >= 0) pattern[pattern_of(i)].saved += item[i].count * (item[i].code.size - cost[i]);
    bool dropped = false;
    for (int i = 0; i < n; i++) {
        Pattern *p = &pattern[order[i]];
        if (p->saved >= p->code.size) continue;
        dropped = true;
        p->call = 0;
    }
    for (int i = 0; i < nitem; i++) if (chosen[i] >= 0 && !pattern[pattern_of(i)].call) chosen[i] = -1;
    return dropped;
}

typedef struct {
    double worth;
    int body, extra;
    Code code;
} Quick;

static int most_worth(const void *a, const void *b)
{
    const Quick *x = a, *y = b;
    return x->worth != y->worth ? (x->worth < y->worth ? 1 : -1) : x->body - y->body;
}

static void speed_up(Pick *pick)
{
    Quick *quick = take((size_t)pick->nbody * sizeof *quick);
    int n = 0, budget = FAST_BYTES;
    for (int i = 0; i < pick->nbody; i++) {
        const Body *b = &pick->body[i];
        double weight = 0;
        for (int k = 0; k < b->shape.n; k++) {
            const int code = b->shape.op[k].code;
            weight += code == O_LOAD || code == O_LOAD_RMW ? 2.5 : code == O_STORE ? 4 : 0;
        }
        if (!weight) continue;
        const Code code = generate(b->shape.op, b->shape.n, b->shape.param, b->shape.params, true, true);
        const int extra = code.size - b->code.size;
        if (!code.why) quick[n++] = (Quick){ (double)b->uses * weight / (extra > 1 ? extra : 1), i, extra, code };
    }
    qsort(quick, (size_t)n, sizeof *quick, most_worth);
    for (int i = 0; i < n; i++) {
        if (quick[i].extra > budget) continue;
        budget -= quick[i].extra;
        pick->body[quick[i].body].code = quick[i].code;
    }
}

Pick pick_bodies(const Block *block, int nblock, int *use)
{
    Table items = { 0 }, patterns = { 0 };
    nitem = roomitem = npattern = roompattern = nuser = roomuser = 0;
    for (int b = 0; b < nblock; b++)
        for (int i = 0; i < block[b].npart; i++, use++) {
            *use = -1;
            if (!block[b].part[i].n) continue;
            Shape s = canonical(&block[b].part[i]);
            if (nitem == roomitem) item = grow(item, &roomitem, sizeof *item);
            int *slot = find(&items, &s, item, sizeof *item, nitem);
            if (!*slot) {
                keep_ops(&s);
                item[nitem] = (Item){ .shape = s, .code = generate(s.op, s.n, NULL, 0, false, false), .pattern = -1 };
                if (item[nitem].code.why) give_up("block %08x: %s", block[b].ir->key, item[nitem].code.why);
                *slot = ++nitem;
            }
            item[*slot - 1].count++;
            *use = *slot - 1;
        }
    for (int i = 0; i < nitem; i++) if (item[i].shape.op[0].code != O_KEEP) add_patterns(&patterns, i);
    cost = take((size_t)nitem * sizeof *cost);
    chosen = take((size_t)nitem * sizeof *chosen);
    owner = take((size_t)nuser * sizeof *owner);
    heap = take((size_t)(npattern + 1) * sizeof *heap);
    for (int i = 0; i < nitem; i++) {
        cost[i] = item[i].code.size;
        chosen[i] = -1;
    }
    for (int i = 0; i < npattern; i++) for (int u = pattern[i].first; u >= 0; u = user[u].next) owner[u] = i;
    choose_greedily(SLOTS, SHORT_CALL);
    choose_greedily(npattern, LONG_CALL);
    int *order = take((size_t)(npattern + 1) * sizeof *order);
    for (int i = 0; i < 3 && choose_again(order); i++) continue;

    Pick pick = { .item = take((size_t)nitem * sizeof *item), .nitem = nitem };
    int *body = take((size_t)npattern * sizeof *body);
    pick.body = take((size_t)nitem * sizeof *pick.body);
    for (int i = 0; i < nitem; i++) {
        if (chosen[i] < 0) continue;
        const int p = pattern_of(i);
        if (!body[p]) {
            pick.body[pick.nbody] = (Body){ .shape = pattern[p].shape, .code = pattern[p].code };
            body[p] = ++pick.nbody;
        }
        item[i].pattern = body[p] - 1;
        pick.body[body[p] - 1].uses += item[i].count;
        memcpy(item[i].value, user[chosen[i]].value, sizeof item[i].value);
    }
    memcpy(pick.item, item, (size_t)nitem * sizeof *item);
    free(item);
    free(pattern);
    free(user);
    if (!paged) speed_up(&pick);
    return pick;
}
