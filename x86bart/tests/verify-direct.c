#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aot_gen.h"
#include "aot_system.h"
#include "bartfile-dos.h"
#include "cle.h"
#include "file.h"
#include "../modules/rv32.h"

enum { MEMORY = 0x110000, STATE = 0x20000000, STACK = 0x21000000, ACCEPTED = 0x23000000, PAGES = 0x24000000, VIDEO = 0x25000000, LINEAR = 0x26000000, RUNTIME = 0x4b000000 };
enum { LOGS = 4096, STACK_SIZE = 65536, STACK_AT = STACK + STACK_SIZE - 256, BUDGET = 4000000 };
enum { AT_STEPS = 108, VIDEO_CELLS = 0x10000, WINDOW = 4096, OFTEN = 0x5000 };

typedef struct { u32 op, a, b, c, d; } Log;
typedef struct {
    u8 *memory, *video;
    bool fault;
    u32 calls, faults, nlog;
    u64 seed;
    Log log[LOGS];
} Side;
typedef struct {
    AotState s;
    bool faults;
    u64 seed;
} Start;

static Side side[2];
static BartfileProgram program;
static BartfileBlock *block;
static u8 *bank, *accepted;
static RvOp *ops;
static u32 *at_bank;
static _Alignas(8) u8 state[BARTFILE_STATE + BARTFILE_KNOWN_BYTES];
static u8 stack[STACK_SIZE];
static struct { u32 tag[2], delta, none; } pages[BARTFILE_PAGE_TAGS];
static struct { u32 from, bytes; } open_ram;
static u32 lent, served, points;
static u32 linear[2][BARTFILE_LINEAR_PAGES][2], touched[8 * BARTFILE_LINEAR_PAGES], ntouched;
static bool filled, stale;
static u32 top;
static unsigned long long quick_runs[2];
static bool flat, paged, own_stack, on_any_stack;
static unsigned long long crossings, refusals, tags, straight, beyond, ranges[2];
static u32 guarded_segments;
static struct { u32 at, size, count, word[4]; } *patched;
static u64 seed;
static const char *const exits[] = { "none", "next block", "interpreter", "leave" };

static u64 mix(u64 x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdull;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ull;
    return x ^ x >> 33;
}

static u32 any(void)
{
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)mix(seed);
}

static u32 edge(void)
{
    static const u32 v[] = { 0, 1, 2, 3, 4, 0x7e, 0x7f, 0x80, 0xff, 0x100, 0x7ffe, 0x7fff, 0x8000, 0x8001, 0xfffa, 0xfffb, 0xfffc, 0xfffd, 0xfffe,
                             0xffff, 0x10000, 0x10001, 0x7fffffff, 0x80000000, 0xffff0000, 0xfffffffe, 0xffffffff };
    const u32 one = v[any() % 27];
    switch (any() & 7) {
    case 0:
    case 1: return any();
    case 2:
    case 3: return any() & 0xffff;
    case 4: return (any() & 0xffff0000) | (one & 0xffff);
    case 5: return any() & 0xff;
    default: return one;
    }
}

static void note(Side *e, u32 op, u32 a, u32 b, u32 c, u32 d)
{
    if (e->nlog < LOGS) e->log[e->nlog] = (Log){ op, a, b, c, d };
    e->nlog++;
}

static u32 *window(Side *e, u32 at) { return (u32 *)(e->video + at); }
static u32 *cell(Side *e, u32 at) { return (u32 *)(e->video + WINDOW) + at; }

static u32 planes(u32 v)
{
    u32 mask = 0;
    for (int i = 0; i < 4; i++) if (v >> i & 1) mask |= 0xffu << 8 * i;
    return mask;
}

static void settle(Side *e)
{
    const u8 *const gr = e->video + BARTFILE_WINDOW_GRAPHICS;
    const u32 bits = gr[BARTFILE_GRAPHICS_BITS] * 0x01010101u & *window(e, BARTFILE_WINDOW_OPEN_BITS), set = planes(gr[1]);
    const u32 size = set || bits != ~0u ? 0 : *window(e, BARTFILE_WINDOW_PLAIN);
    *window(e, BARTFILE_WINDOW_BITS) = bits;
    *window(e, BARTFILE_WINDOW_SET_MASK) = set;
    *window(e, BARTFILE_WINDOW_SET_VALUE) = planes(gr[0]) & set;
    *window(e, BARTFILE_WINDOW_WRITE) = size;
    *window(e, BARTFILE_WINDOW_WRITE + 4) = size ? size - 1 : 0;
    *window(e, BARTFILE_WINDOW_ONE) = size & *window(e, BARTFILE_WINDOW_SINGLE);
}

static bool sequencer(Side *e, u32 port, u32 v, u32 size)
{
    u8 *const index = e->video + BARTFILE_WINDOW_SEQUENCER_INDEX;
    if (!lent || size > 2 || port - BARTFILE_SEQUENCER_PORT >= 3 - size) return false;
    if (port == BARTFILE_SEQUENCER_PORT) *index = v & 7;
    if (port == BARTFILE_SEQUENCER_PORT && size == 1) return true;
    if (*index != BARTFILE_SEQUENCER_MASK) return false;
    const u32 mask = v >> 8 * (size - 1) & 15, one = __builtin_popcount(mask) == 1 ? ~0u : 0;
    e->video[BARTFILE_WINDOW_SEQUENCER + BARTFILE_SEQUENCER_MASK] = mask;
    *window(e, BARTFILE_WINDOW_MASK) = planes(mask);
    *window(e, BARTFILE_WINDOW_SPOT) = *window(e, BARTFILE_WINDOW_CELLS) + (mask >> 1) - (mask >> 3);
    *window(e, BARTFILE_WINDOW_SINGLE) = one;
    *window(e, BARTFILE_WINDOW_ONE) = one & *window(e, BARTFILE_WINDOW_WRITE);
    served++;
    return true;
}

static bool graphics(Side *e, u32 port, u32 v, u32 size)
{
    u8 *const index = e->video + BARTFILE_WINDOW_INDEX, *const gr = e->video + BARTFILE_WINDOW_GRAPHICS;
    if (!lent || size > 2 || port - BARTFILE_GRAPHICS_PORT >= 3 - size) return false;
    if (port == BARTFILE_GRAPHICS_PORT) *index = v & 15;
    if (port == BARTFILE_GRAPHICS_PORT && size == 1) return true;
    if (*index > 1 && *index != BARTFILE_GRAPHICS_BITS) return false;
    gr[*index] = v >> 8 * (size - 1) & (*index > 1 ? 0xff : 15);
    settle(e);
    served++;
    return true;
}

static void masked(Side *e, u32 at, u32 v)
{
    const u32 set = *window(e, BARTFILE_WINDOW_SET_MASK), bits = *window(e, BARTFILE_WINDOW_BITS), mask = *window(e, BARTFILE_WINDOW_MASK);
    const u32 data = *window(e, BARTFILE_WINDOW_COLORS) ? planes(v) : ((v & 0xff) * 0x01010101u & ~set) | *window(e, BARTFILE_WINDOW_SET_VALUE);
    *cell(e, at) = (*cell(e, at) & ~mask) | (((data & bits) | (*window(e, BARTFILE_WINDOW_LATCH) & ~bits)) & mask);
    e->video[BARTFILE_WINDOW_MARKS + (at >> BARTFILE_WINDOW_PIECE)] = 1;
    points++;
}

static bool video(Side *e, u32 a, u32 size, u32 kind, u32 *v)
{
    const u32 at = a - 0xa0000, wide = size == 2;
    if (size == 1 && kind > 5 && at >= *window(e, BARTFILE_WINDOW_WRITE) && at < *window(e, BARTFILE_WINDOW_MASKED)) {
        masked(e, at, *v);
        return true;
    }
    if (size == 4 || at >= *window(e, (kind < 6 ? BARTFILE_WINDOW_READ : BARTFILE_WINDOW_WRITE) + 4 * wide)) return false;
    if (kind < 6) {
        const u32 by = 8 * *window(e, BARTFILE_WINDOW_PLANE);
        *v = *cell(e, at) >> by & 0xff;
        if (wide) *v |= (*cell(e, at + 1) >> by & 0xff) << 8;
        *window(e, BARTFILE_WINDOW_LATCH) = *cell(e, at + wide);
        return true;
    }
    const u32 mask = *window(e, BARTFILE_WINDOW_MASK);
    for (u32 i = 0; i < size; i++) {
        *cell(e, at + i) = (*cell(e, at + i) & ~mask) | ((*v >> 8 * i & 0xff) * 0x01010101u & mask);
        e->video[BARTFILE_WINDOW_MARKS + ((at + i) >> BARTFILE_WINDOW_PIECE)] = 1;
    }
    return true;
}

static u32 *tag_of(u32 a) { return (u32 *)state + BARTFILE_PATCHED / 4 + (a & (BARTFILE_PATCHES - 1)); }
static bool tagged(u32 a, u32 size, u32 slot) { return !paged && *tag_of(a) == (a | (size >> 1) << 30) && (!flat || pages[slot].tag[0] == a >> 12); }

static bool by_linear(Side *e, u32 a, u32 size, u32 kind, u32 *at)
{
    const u32 page = a >> 12, slot = page & (BARTFILE_PAGE_TAGS - 1), way = kind > 5;
    if (!flat || open_ram.bytes || a & (size - 1) || a >> BARTFILE_LINEAR_BITS != top || (way && size < 4 && a >> 17 == 5)) return false;
    u32 *const row = linear[e - side][page & (BARTFILE_LINEAR_PAGES - 1)];
    u32 delta = row[way];
    if (delta) straight++, beyond += top != 0;
    else if (way && row[0] && *tag_of(a) == (a | (size >> 1) << 30)) {
        delta = row[0];
        tags++;
    } else {
        if (pages[slot].tag[way] != page) return false;
        delta = row[way] = pages[slot].delta;
        if (!linear[!(e - side)][page & (BARTFILE_LINEAR_PAGES - 1)][way]) touched[ntouched++] = page & (BARTFILE_LINEAR_PAGES - 1);
        filled = true;
        if (e == &side[1]) *(u32 *)(state + BARTFILE_FILLED) = 1;
    }
    *at = a + delta - RV_RAM;
    return true;
}

static bool across_words(Side *e, u32 a, u32 size, u32 kind, u32 *at)
{
    const u32 way = kind > 5;
    if (!flat || open_ram.bytes || !(a & (size - 1)) || (a & 4095) + size > 4096 || a >> BARTFILE_LINEAR_BITS != top || (way && size < 4 && a >> 17 == 5)) return false;
    const u32 delta = linear[e - side][a >> 12 & (BARTFILE_LINEAR_PAGES - 1)][way];
    *at = a + delta - RV_RAM;
    return delta;
}

static bool quick(Side *e, u32 a, u32 size, u32 kind, u32 *v)
{
    const u32 page = a >> 12, slot = (a + size - 1) >> 12 & (BARTFILE_PAGE_TAGS - 1);
    u32 at = a;
    if (by_linear(e, a, size, kind, &at) || across_words(e, a, size, kind, &at)) {
        if (kind < 6) *v = 0;
        kind < 6 ? memcpy(v, e->memory + at, size) : memcpy(e->memory + at, v, size);
        return true;
    }
    if (!flat || a - open_ram.from >= open_ram.bytes) {
        if (!paged && a >> 17 == 5) return video(e, a, size, kind, v);
        const bool patch = kind > 5 && pages[slot].tag[1] != page && tagged(a, size, slot);
        if (pages[slot].tag[kind > 5] != page && !patch) return paged && video(e, a, size, kind, v);
        if (patch) tags++;
        if (flat || !patch) at = a + pages[slot].delta - RV_RAM;
    }
    if (kind < 6) *v = 0;
    kind < 6 ? memcpy(v, e->memory + at, size) : memcpy(e->memory + at, v, size);
    return true;
}

static bool plain(u32 a) { return a < 0xa0000 || (a >= 0xc0000 && a <= MEMORY - 4); }

static bool crosses(Side *e, u32 a, u32 size, u32 op)
{
    if (!paged || (a & 4095) + size <= 4096) return false;
    note(e, op + 200, a, size, 0, 0);
    crossings++;
    return true;
}

static u32 offset(u32 key) { return key & (flat ? 0xfffff : 0xffff); }

static u32 ip_at(u32 at)
{
    return (u32)bartfile_dos_ip(&program, at, NULL);
}

static bool faults(Side *e)
{
    const u32 n = e->calls++;
    if (!e->faults || mix(e->seed + n * 977) % e->faults) return false;
    e->fault = true;
    return true;
}

static u32 read_memory(Side *e, u32 a, u32 size, u32 op)
{
    const u32 mask = size == 4 ? ~0u : (1u << size * 8) - 1;
    const u32 page = a >> 12, slot = page & (BARTFILE_PAGE_TAGS - 1);
    u32 v = 0;
    if (flat && a >> 17 == 5 && (a & 4095) + size <= 4096 && pages[slot].tag[0] == page) {
        memcpy(&v, e->memory + a + pages[slot].delta - RV_RAM, size);
        return v;
    }
    if (faults(e)) {
        note(e, op + 100, a, size, 0, 0);
        return 0;
    }
    if (plain(a)) memcpy(&v, e->memory + a, size);
    else v = (u32)mix(e->seed ^ a * 31ull ^ e->calls) & mask;
    note(e, op, a, size, v, 0);
    return v;
}

static void write_memory(Side *e, u32 a, u32 size, u32 v, u32 op)
{
    const bool fault = faults(e);
    note(e, op + (fault ? 100 : 0), a, size, v & (size == 4 ? ~0u : (1u << size * 8) - 1), 0);
    if (!fault && plain(a)) memcpy(e->memory + a, &v, size);
}

static u64 read_slot(Side *e, u32 a, u32 size, u32 op)
{
    if (crosses(e, a, size, op)) return AOT_RESULT(0, AOT_INTERP);
    e->fault = false;
    const u32 v = read_memory(e, a, size, op), refused = e->fault;
    e->fault = false;
    return AOT_RESULT(v, refused ? AOT_INTERP : AOT_CONTINUE);
}

static u32 write_slot(Side *e, u32 a, u32 size, u32 v)
{
    if (crosses(e, a, size, 22)) return AOT_INTERP;
    if (mix(e->seed * 3 + (a >> 2)) % 5 == 0) {
        note(e, 1, a, size, v & (size == 4 ? ~0u : (1u << size * 8) - 1), 0);
        return AOT_INTERP;
    }
    e->fault = false;
    write_memory(e, a, size, v, 22);
    const u32 refused = e->fault;
    e->fault = false;
    return refused ? AOT_INTERP : AOT_CONTINUE;
}

static void low(u32 *r, u32 v) { *r = (*r & 0xffff0000) | (v & 0xffff); }

static void step_register(u32 *r, u32 by, u32 mask) { *r = (*r & ~mask) | ((*r + by) & mask); }

static u32 repeat_slot(Side *e, AotState *s, u32 op)
{
    const u32 kind = op & 0xff, size = op >> 8 & 15, src = s->base[op >> 12 & 15], es = s->base[0], step = s->df * size;
    const u32 mask = size == 4 ? ~0u : (1u << size * 8) - 1;
    const u32 wide = op & AOT_REPEAT_WIDE ? ~0u : 0xffff;
    const bool compare = kind == 0xa6 || kind == 0xae;
    u32 done = 0;
    note(e, 2, op, s->r[1] & wide, s->r[6] & wide, s->r[7] & wide);
    note(e, 3, src, es, s->df, s->r[0]);
    if ((s->r[1] & wide) > 0xffff) s->r[1] &= 0xffff;
    if (mix(e->seed * 5 + s->r[7] % 65536) % 5 == 0) return AOT_INTERP;
    e->fault = false;
    while (s->r[1] & wide) {
        u32 a = s->r[0] & mask, b = 0;
        if (kind == 0x6c) a = mix(e->seed ^ s->r[2] % 65536 * 131ull ^ done) & mask;
        if (kind == 0xa4 || kind == 0xa6 || kind == 0xac || kind == 0x6e) a = read_memory(e, src + (s->r[6] & wide), size, 10);
        if (!e->fault && compare) b = read_memory(e, es + (s->r[7] & wide), size, 10);
        if (!e->fault && kind == 0x6e) note(e, 8, s->r[2] & 0xffff, size, done, a);
        if (!e->fault && (kind == 0xa4 || kind == 0xaa || kind == 0x6c)) write_memory(e, es + (s->r[7] & wide), size, a, 11);
        if (e->fault) break;
        if (kind == 0xa4 || kind == 0xa6 || kind == 0xac || kind == 0x6e) step_register(&s->r[6], step, wide);
        if (kind == 0xac) s->r[0] = (s->r[0] & ~mask) | a;
        else if (kind != 0x6e) step_register(&s->r[7], step, wide);
        step_register(&s->r[1], -1u, wide);
        done++;
        if (!compare) continue;
        s->cc_dst = a - b;
        s->cc_src = b;
        s->cc_op = OP_SUB + (size >> 1);
        if ((a == b) != (op >> 16 & 1)) break;
    }
    s->steps -= !e->fault + (done >> 4);
    return e->fault ? AOT_INTERP : AOT_CONTINUE;
}

static u32 set_flags_slot(Side *e, AotState *s, u32 v)
{
    v = (v & 0x7fd5) | (s->eflags & 0xffff0000);
    note(e, 4, v, s->eflags, 0, 0);
    s->cc_op = OP_EFLAGS;
    s->cc_src = v & FLAGS_;
    s->df = v & 0x400 ? -1 : 1;
    s->eflags = (v & ~(FLAGS_ | 0x400)) | 2;
    const u32 status = mix(e->seed * 7 + v) % 8;
    return status == AOT_INTERP || status == AOT_LEAVE ? status : AOT_CONTINUE;
}

static u32 interrupt_slot(Side *e, AotState *s, u32 vector)
{
    note(e, 5, vector, s->eip, s->r[4], s->base[2]);
    note(e, 6, s->sel[1], aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | s->eflags, s->df, 0);
    if (mix(e->seed * 11 + vector) % 4 == 0) return AOT_INTERP;
    low(&s->r[4], s->r[4] - 6);
    s->eflags &= ~0x300u;
    s->sel[1] = mix(e->seed + vector) & 0xffff;
    s->base[1] = s->sel[1] << 4;
    s->eip = mix(e->seed - vector) & 0xffff;
    return AOT_LEAVE;
}

static u32 system_slot(Side *e, AotState *s, u32 op, u32 a, u32 b)
{
    if (op == AOT_SYSTEM_ROOM) return AOT_CONTINUE;
    op &= ~AOT_SYSTEM_ANY;
    const u32 what = op & ~AOT_SYSTEM_WIDE, flags = aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | s->eflags | (s->df & 0x400);
    const u64 key = e->seed * 13 + op * 7 + a;
    note(e, 12, op, a, op < 6 ? 0 : b, op < 6 ? 0 : s->eip);
    if (mix(key) % 5 == 0) return AOT_INTERP;
    if (op < 6) {
        s->sel[op] = a & 0xffff;
        if (!flat || op > 3) s->base[op] = mix(key + 1) & 0x7ffff;
        return AOT_CONTINUE;
    }
    note(e, 13, flags, s->r[4], s->sel[1], s->steps);
    if (what == AOT_SYSTEM_STI || what == AOT_SYSTEM_POPF) {
        const u32 now = what == AOT_SYSTEM_STI ? flags | 0x200 : mix(key + 2) & 0x7fd5;
        if (what == AOT_SYSTEM_POPF) s->r[4] += op & AOT_SYSTEM_WIDE ? 4 : 2;
        s->cc_op = OP_EFLAGS;
        s->cc_src = now & FLAGS_;
        s->cc_dst = s->cc_src2 = 0;
        s->df = now & 0x400 ? -1 : 1;
        s->eflags = now & ~(FLAGS_ | 0x400);
        return what == AOT_SYSTEM_POPF && mix(key + 3) % 4 == 0 ? AOT_LEAVE : AOT_CONTINUE;
    }
    s->sel[1] = mix(key + 4) & 0xffff;
    s->eip = mix(key + 5);
    s->r[4] = mix(key + 6);
    return AOT_LEAVE;
}

static u32 port_status(u64 x)
{
    static const u8 status[] = { AOT_CONTINUE, AOT_CONTINUE, AOT_INTERP, AOT_LEAVE };
    return status[mix(x) % 4];
}

static u64 port_read_slot(Side *e, AotState *s, u32 port, u32 size)
{
    const u32 v = mix(e->seed ^ port * 131ull ^ size) & (size == 4 ? ~0u : (1u << size * 8) - 1);
    note(e, 7, port, size, s->steps, v);
    return AOT_RESULT(v, port_status(e->seed + port));
}

static u32 port_write_slot(Side *e, AotState *s, u32 port, u32 v, u32 size)
{
    note(e, 8, port, size, s->steps, v & (size == 4 ? ~0u : (1u << size * 8) - 1));
    return port_status(e->seed - port);
}

static u64 read_reference(u32 a, u32 size, u32 op)
{
    u32 v;
    return quick(side, a, size, op == 20 ? 0 : 3, &v) ? AOT_RESULT(v, AOT_CONTINUE) : read_slot(side, a, size, op);
}

static u32 write_reference(u32 a, u32 size, u32 v) { return quick(side, a, size, 6, &v) ? AOT_CONTINUE : write_slot(side, a, size, v); }

#define LOAD_AS(name, size, op) u64 name(AotState *s, u32 a) { return (void)s, read_reference(a, size, op); }
#define STORE_AS(name, size) u32 name(AotState *s, u32 a, u32 v) { return (void)s, write_reference(a, size, v); }
LOAD_AS(aot_read8, 1, 20)
LOAD_AS(aot_read16, 2, 20)
LOAD_AS(aot_read32, 4, 20)
LOAD_AS(aot_modify8, 1, 21)
LOAD_AS(aot_modify16, 2, 21)
LOAD_AS(aot_modify32, 4, 21)
STORE_AS(aot_write8, 1)
STORE_AS(aot_write16, 2)
STORE_AS(aot_write32, 4)
u32 aot_repeat(AotState *s, u32 op) { return repeat_slot(side, s, op); }
u64 aot_port_read(AotState *s, u32 port, u32 size) { return port_read_slot(side, s, port, size); }
u32 aot_port_write(AotState *s, u32 port, u32 v, u32 size) { return sequencer(side, port, v, size) || graphics(side, port, v, size) ? AOT_CONTINUE : port_write_slot(side, s, port, v, size); }
u32 aot_set_flags(AotState *s, u32 v) { return set_flags_slot(side, s, v); }
u32 aot_interrupt(AotState *s, u32 vector) { return interrupt_slot(side, s, vector); }
u32 aot_system(AotState *s, u32 op, u32 a, u32 b) { return system_slot(side, s, op, a, b); }

static bool runtime_call(BartRv *m, u32 pc)
{
    enum {
#include "../modules/abi.h"
        , CALLS };
    const u32 number = (pc - RUNTIME) / 16;
    Side *e = &side[1];
    u32 p[8];
    if (pc < RUNTIME || pc % 16 || number >= CALLS) return false;
    memcpy(p, m->x + 10, sizeof p);
    for (int k = 5; k < 32; k++) if (k < 8 || k > 27 || (k > 9 && k < 18)) m->x[k] = 0xdeadbe00 + k;
    if (number <= aot_modify32) {
        u32 v, at;
        const bool helper = m->x[2] != STACK_AT - 64 || across_words(e, p[1], 1u << number % 3, number, &at);
        const u64 got = helper && quick(e, p[1], 1u << number % 3, number, &v) ? AOT_RESULT(v, AOT_CONTINUE) : read_slot(e, p[1], 1u << number % 3, number <= aot_read32 ? 20 : 21);
        m->x[10] = (u32)got;
        m->x[11] = got >> 32;
        return true;
    }
    if (number <= aot_write32) {
        u32 at;
        m->x[10] = across_words(e, p[1], 1u << number % 3, number, &at) && quick(e, p[1], 1u << number % 3, number, &p[2]) ? AOT_CONTINUE : write_slot(e, p[1], 1u << number % 3, p[2]);
        return true;
    }
    AotState *s = (AotState *)state;
    if (number == aot_port_read) {
        const u64 got = port_read_slot(e, s, p[1], p[2]);
        m->x[10] = (u32)got;
        m->x[11] = got >> 32;
        return true;
    }
    m->x[10] = number == aot_repeat ? repeat_slot(e, s, p[1]) : number == aot_port_write ? port_write_slot(e, s, p[1], p[2], p[3])
             : number == aot_set_flags ? set_flags_slot(e, s, p[1]) : number == aot_system ? system_slot(e, s, p[1], p[2], p[3]) : interrupt_slot(e, s, p[1]);
    return true;
}

static void set(u32 at, u32 v) { memcpy(state + at, &v, 4); }
static u32 get(u32 at)
{
    u32 v;
    memcpy(&v, state + at, 4);
    return v;
}

static u32 mark_of(const BartfileBlock *b)
{
    const u32 low = bank[b->bank] | (u32)bank[b->bank + 1] << 8;
    return bartfile_marks_data(low) ? low : 0;
}

static bool needs(const BartfileBlock *b, int g)
{
    const u32 mark = mark_of(b);
    return mark != BARTFILE_NO_DATA && mark != (g ? BARTFILE_ONLY_ES : BARTFILE_ONLY_DS);
}

static u32 half_at(u32 at) { return bank[at] | (u32)bank[at + 1] << 8; }

static u32 called_at(u32 at)
{
    const u32 low = half_at(at);
    if ((low & 0xfc03) == 0xa002) return le_word(bank + BARTFILE_JUMPS + (low >> 2 & 255) * 4) - RV_SLOT;
    return (low & 0xfff) == 0xef ? at + rv_wide(le_word(bank + at)).imm : 0;
}

static u32 behind_check(const BartfileBlock *b)
{
    const u32 first = b->bank + 2 * !!mark_of(b);
    if (!b->checked) return first;
    const u32 to = called_at(first);
    if (to != program.word[BARTFILE_GUARD] && to != program.word[BARTFILE_CHECK]) {
        printf("%08x has no check\n", b->key);
        exit(2);
    }
    return first + ((half_at(first) & 3) == 3 ? 4 : 2) + 2 * (to == program.word[BARTFILE_GUARD]);
}

static u32 jump_at(u32 at) { return (half_at(at) & 0xfff) == 0x6f ? at + rv_wide(le_word(bank + at)).imm : 0; }

static u32 quick_body(const BartfileBlock *b)
{
    const u32 at = behind_check(b), to = b->counted ? jump_at(at + ((half_at(at) & 3) == 3 ? 4 : 2)) : 0;
    return to < program.word[BARTFILE_STUBS] ? 0 : to;
}

static u32 quick_entry(const BartfileBlock *b)
{
    u32 at = quick_body(b);
    if (!at) return 0;
    at -= (half_at(at - 2) & 0xef83) == 0xd01 && (half_at(at - 4) & 0xfffff) != 0x0d13 ? 2 : 4;
    return at - 4 * ((le_word(bank + at - 4) & 0x1fff07f) == 0x01a05063);
}

static void stop_at(const BartfileBlock *b, bool stop)
{
    const u32 quick_at = quick_entry(b);
    ops[b->bank / 2] = ops[behind_check(b) / 2] = (RvOp){ .op = RV_BAD, .known = stop };
    if (quick_at) ops[quick_at / 2] = (RvOp){ .op = RV_BAD, .known = stop };
}

static u32 behind_jump(const BartfileBlock *b)
{
    const u32 at = behind_check(b);
    return at + ((half_at(at) & 3) == 3 ? 4 : 2) + 4;
}

static bool run(BartRv *m, const BartfileBlock *b)
{
    const u32 plain_at = quick_entry(b) ? behind_jump(b) : 0;
    if (plain_at) ops[plain_at / 2] = (RvOp){ 0 };
    *m = (BartRv){ .payload = bank, .size = program.head.bank, .ops = ops, .allow_misaligned = true, .call = runtime_call, .areas = 7,
                   .area = { { RV_RAM, MEMORY, side[1].memory, true }, { STATE, sizeof state, state, true }, { STACK, sizeof stack, stack, true },
                             { ACCEPTED, program.head.nfunction, accepted, false },
                             { PAGES, sizeof pages, (u8 *)pages, false }, { VIDEO, WINDOW + 4 * VIDEO_CELLS, side[1].video, true },
                             { LINEAR, sizeof linear[1], (u8 *)linear[1], true } } };
    for (int i = 5; i < 32; i++) m->x[i] = 0xc0de0000 + i;
    m->x[1] = RV_END;
    m->x[2] = STACK_AT;
    m->x[10] = STATE;
    m->x[11] = RV_SLOT + b->bank;
    const bool ok = bart_rv_run(m, RV_SLOT + program.word[BARTFILE_ENTER], BUDGET);
    stale |= *(u32 *)(state + BARTFILE_FILLED);
    if (plain_at) quick_runs[ops[plain_at / 2].known]++;
    return ok;
}

static void random_windows(void);

static u32 near_wants(u32 a, u32 last, bool store)
{
    const u32 page = a >> 12, slot = page & (BARTFILE_PAGE_TAGS - 1), from = a - open_ram.from;
    if ((a & 4095) + last > 4095) return 0;
    if (open_ram.bytes) return from < open_ram.bytes && from + last < open_ram.bytes ? a + RV_RAM : 0;
    if (a >> BARTFILE_LINEAR_BITS != top || (store && a >> 17 == 5)) return 0;
    u32 *const row = linear[0][page & (BARTFILE_LINEAR_PAGES - 1)];
    if (!row[store] && pages[slot].tag[store] == page) {
        row[store] = pages[slot].delta;
        touched[ntouched++] = page & (BARTFILE_LINEAR_PAGES - 1);
        filled = true;
        return a + row[store];
    }
    return row[store] ? a + row[store] : 0;
}

static u32 near_misses(int number)
{
    seed = mix(number * 7919ull + 3);
    random_windows();
    memset(state, 0, sizeof state);
    set(BARTFILE_PAGES, PAGES);
    set(BARTFILE_OPEN, open_ram.bytes ? open_ram.from : LINEAR - (top << (BARTFILE_LINEAR_BITS - 9)));
    set(BARTFILE_OPEN_BYTES, open_ram.bytes);
    set(BARTFILE_OPEN_AT, open_ram.bytes ? RV_RAM : top << BARTFILE_LINEAR_BITS);
    u8 was[sizeof state];
    memcpy(was, state, sizeof state);
    u32 wrong = 0;
    for (int i = 0; i < 64; i++) {
        const bool store = any() & 1;
        const u32 edge = open_ram.from + open_ram.bytes, how = any() & 7, last = any() & 3 ? any() % 32 : any() & 4095;
        const u32 a = how == 0 ? any() : how == 1 && open_ram.bytes ? edge - any() % 64 : how == 2 ? (any() % (MEMORY >> 12) << 12) + 4095 - last + any() % 3 : (open_ram.bytes ? 0 : top << BARTFILE_LINEAR_BITS) + any() % MEMORY;
        BartRv m = { .payload = bank, .size = program.head.bank, .ops = ops, .allow_misaligned = true, .areas = 3,
                     .area = { { STATE, sizeof state, state, true }, { PAGES, sizeof pages, (u8 *)pages, false }, { LINEAR, sizeof linear[1], (u8 *)linear[1], true } } };
        for (int r = 1; r < 32; r++) m.x[r] = 0xc0de0000 + (u32)r;
        m.x[5] = RV_END;
        m.x[6] = last;
        m.x[7] = get(BARTFILE_OPEN);
        m.x[8] = STATE;
        m.x[10] = a;
        m.x[16] = open_ram.bytes;
        m.x[27] = get(BARTFILE_OPEN_AT);
        u32 kept[32];
        memcpy(kept, m.x, sizeof kept);
        const u32 want = near_wants(a, last, store);
        bool ok = bart_rv_run(&m, le_word(bank + 4 * (store ? BARTFILE_NEAR_STORE : BARTFILE_NEAR_LOAD)), 64) && m.x[10] == want;
        for (int r = 1; r < 32; r++) ok &= r == 6 || r == 10 || m.x[r] == kept[r];
        ok &= !!get(BARTFILE_FILLED) == filled && (!filled || !memcmp(linear[0], linear[1], sizeof linear[0]));
        if (!ok && !wrong) printf("MISMATCH a range of %u bytes at %x, %s: %x, not %x\n", last + 1, a, store ? "store" : "load", m.x[10], want);
        wrong += !ok;
        ranges[!!want]++;
    }
    stale |= filled;
    set(BARTFILE_FILLED, 0);
    wrong += memcmp(was, state, sizeof state) != 0;
    return wrong;
}

static void open_segment(AotState *s, int g, u32 limit)
{
    for (int i = 0; i < 6; i++) {
        const u32 last = limit - ((1u << i % 3) - 1);
        s->ok[g][i / 3][i % 3] = last + (last != ~0u);
    }
}

static void flat_start(AotState *s)
{
    for (int i = 0; i < 8; i++) {
        const u32 how = any() & (i == 4 ? 7 : 3);
        if (how > 1) s->r[i] = any() % 0xa0000;
        else if (how) s->r[i] = any() % 0x400;
    }
    s->rs = any() & 3 ? any() & 0xfffff000 : 0;
    for (int i = 0; i < BARTFILE_OBJECTS; i++) s->object[i] = any() & 7 ? any() % 0x80000 : any();
    s->eip = any();
    for (int i = 0; i < 6; i++) {
        const bool fixed = i == 0 || i == 2 || i == 3;
        s->sel[i] = any() & 0xffff;
        s->base[i] = fixed || any() & 1 ? 0 : any() % 0x90000;
        open_segment(s, i, fixed || any() & 1 ? ~0u : any() % 0xa0000);
    }
    for (int i = 0; on_any_stack && !own_stack && i < 8; i++) if (s->r[i] + 0x100 < 0x200) s->r[i] = 0x100;
    if (own_stack) {
        s->base[2] = any() % 0x90000;
        open_segment(s, 2, any() % 0xa0000);
    }
}

u32 aot_store_to;

static bool fair;

static void random_windows(void)
{
    top = !flat || fair || any() & 1 ? 0 : any() & 1 ? 0x80 : any() & 0xff;
    const bool rows = any() & 1, all = fair || (any() & 3) == 0;
    const u32 window = top << (BARTFILE_LINEAR_BITS - 12);
    for (u32 i = 0; i < BARTFILE_PAGE_TAGS; i++) {
        const u32 page = any() & 7 ? window | i : any() >> 12 & ~1023u | i, to = any() % (MEMORY >> 12);
        for (int k = 0; k < 2; k++) pages[i].tag[k] = any() & 1 && (!flat || rows || page >> 5 != 5) ? page : ~0u;
        if (flat && pages[i].tag[1] == page && page >> 5 != 5) pages[i].tag[0] = page;
        pages[i].delta = RV_RAM + ((any() & 1 && page < MEMORY >> 12 ? page : to) << 12) - (page << 12);
    }
    open_ram.from = any() & 1 ? 0 : any() % 0xa0000;
    open_ram.bytes = !fair && any() & (flat ? 1 : 3) ? any() % (0xa0000 - open_ram.from) : 0;
    if (fair && any() & 1) {
        open_ram.from = 0;
        open_ram.bytes = 0xa0000;
    }
    if (stale) memset(linear, 0, sizeof linear);
    stale = false;
    for (; ntouched; ntouched--) for (int k = 0; k < 4; k++) linear[k >> 1][touched[ntouched - 1]][k & 1] = 0;
    for (u32 page = 0; flat && !open_ram.bytes && page < MEMORY >> 12; page++) {
        if ((any() & 3 && !all) || (!rows && page >> 5 == 5)) continue;
        const u32 other = RV_RAM + (any() % (MEMORY >> 12) << 12) - ((window | page) << 12), one = any() & 1;
        const u32 delta = pages[page].tag[0] == (window | page) || pages[page].tag[1] == (window | page) ? pages[page].delta : other;
        linear[0][page][one] = linear[1][page][one] = delta;
        if (any() & 1 || all || (flat && one)) linear[0][page][!one] = linear[1][page][!one] = delta;
        touched[ntouched++] = page;
    }
    filled = false;
    const u32 size = any() & 3 ? 1 + any() % VIDEO_CELLS : 0, read = any() & 3 && !(flat && rows) ? 1 + any() % VIDEO_CELLS : 0, plane = any() & 3;
    const u32 mask = (any() & 1 ? 0xff : 0) | (any() & 1 ? 0xff00 : 0) | (any() & 1 ? 0xff0000 : 0) | (any() & 1 ? 0xff000000 : 0);
    const bool one = __builtin_popcount(mask) == 8;
    const u32 mode = any() & 1 ? 0 : any() % 3, whole = any() & 1;
    const u32 word[] = { size, size ? size - 1 : 0, read, read ? read - 1 : 0, VIDEO + WINDOW, mask, plane, any(), one ? size : 0, VIDEO + WINDOW + (one ? __builtin_ctz(mask) / 8 : 0),
                         size, 0, 0, 0, mode == 2, mode ? 0 : size, mode == 1 ? 0 : ~0u, one ? ~0u : 0 };
    const u8 gr[] = { any() & 15, whole ? 0 : any() & 15 }, bits = whole ? 0xff : any();
    _Static_assert(sizeof word == BARTFILE_WINDOW_INDEX, "window");
    lent = any() & 1;
    for (int i = 0; i < 2; i++) {
        memcpy(side[i].video, word, sizeof word);
        side[i].video[BARTFILE_WINDOW_INDEX] = whole ? 8 : plane & 1;
        side[i].video[BARTFILE_WINDOW_SEQUENCER_INDEX] = read & 1 ? BARTFILE_SEQUENCER_MASK : plane;
        memcpy(side[i].video + BARTFILE_WINDOW_GRAPHICS, gr, sizeof gr);
        side[i].video[BARTFILE_WINDOW_GRAPHICS + BARTFILE_GRAPHICS_BITS] = bits;
        settle(&side[i]);
    }
}

static u32 block_bytes;

static u32 page_end(u32 at) { return (1 + any() % 0x80) * 4096 - at + any() % 9 - 4; }

static void paged_start(AotState *s, const BartfileBlock *b, u32 bytes)
{
    const u32 start = (1 + any() % 0x80) * 4096 + (any() & 3 ? any() & 0xfff : 0xff0 - bytes + any() % 7 - 3);
    if (flat) {
        for (int i = 0; i < 8; i++) if (any() & 1) s->r[i] = page_end(0);
        s->base[1] = 0;
        s->rs = start - offset(b->key);
        return;
    }
    s->base[1] = start - offset(b->key);
    for (int g = 0; g < 6; g++) {
        const u32 how = any() & 7, kind = any() & 15, by = g == 2 ? 4 + (any() & 1) : 3 + (any() & 3) + (any() & 1);
        if (g != 1) s->base[g] = how < 5 ? page_end(s->r[by] & 0xffff) : any() % 0x90000;
        open_segment(s, g, kind < 13 ? 0xffff : kind < 14 ? any() & 0xffff : any() % 0x20000);
        if (kind == 14) memset(s->ok[g][1], 0, sizeof s->ok[g][1]);
        if (kind == 15) memset(s->ok[g], 0, sizeof s->ok[g]);
    }
}

static Start random_start(const BartfileBlock *b, int number)
{
    Start t = { 0 };
    AotState *s = &t.s;
    seed = mix(b->key * 1000003ull + number * 7919ull + 1);
    for (int i = 0; i < 8; i++) s->r[i] = edge();
    if (any() & 1) s->r[1] = (s->r[1] & 0xffff0000) | any() % 40;
    if (number % 3 == 1) for (int i = 3; i < 8; i++) if (any() & 1) s->r[i] = (s->r[i] & 0xffff0000) | ((any() % 9 - 4) & 0xffff);
    s->cc_dst = edge();
    s->cc_src = edge();
    s->cc_src2 = any() & 1;
    const u32 kind = any() % 38;
    s->cc_op = kind < 33 ? 2 + 4 * (kind / 3) + kind % 3 : kind == 33 ? 1 : 12 + kind;
    s->rs = any() % 3 ? any() % 0x3000 : 0;
    for (int i = 0; i < 6; i++) s->sel[i] = any() & 3 ? any() % 0x9000 : any() & 0xffff;
    s->sel[1] = (b->key >> 16) + s->rs;
    for (int i = 0; i < 6; i++) s->base[i] = s->sel[i] << 4;
    s->eflags = any() & 0x3ffff;
    s->ram_end = any() % 4 ? 0x9fffd : any() % 0x9fffd;
    s->eip = any() & 0xffff;
    s->steps = 1 + (s32)(any() % 60);
    s->df = any() & 3 ? 1 : -1;
    u32 end = (program.dos.base + s->rs) * 16 + program.high;
    if ((any() & 7) == 0) end = 0;
    else if ((any() & 3) == 0) end = any() % 0xe0000;
    s->store_from = end > s->ram_end ? s->ram_end : end;
    aot_store_to = any() & 1 ? s->ram_end : s->store_from + any() % (s->ram_end - s->store_from + 1);
    fair = flat && quick_entry(b) && any() & 1;
    random_windows();
    if (flat) flat_start(s);
    if (flat || paged) s->ram_end = s->store_from = aot_store_to = 0;
    if (fair && any() & 1) s->steps += (s32)(any() % 400);
    for (int i = 0; fair && i < 8 + BARTFILE_OBJECTS; i++) {
        u32 *const at = i < 8 ? &s->r[i] : &s->object[i - 8];
        *at = any() & 3 ? any() % 0x90000 & ~3u : OFTEN;
    }
    if (fair && any() & 1) s->r[any() & 7] = 0xa0000 + (any() % VIDEO_CELLS & ~3u);
    if (flat && !fair && any() & 1)
        for (int g = 0; g < 4; g += 3) {
            if (needs(b, g)) continue;
            open_segment(s, g, any() % 0x20000);
            s->base[g] = any() & 0x7ffff;
        }
    if (paged) paged_start(s, b, block_bytes);
    if (!fair && (any() & 3) == 0) {
        const int g = (int[]){ 0, 3, 4, 5, 2 }[any() % 5];
        if (flat) for (int i = 0; i < 8; i++) if (any() & 1) s->r[i] = 0xa0000 + any() % 0x10000;
        if (!flat && !paged) s->sel[g] = 0xa000;
        if (!flat) s->base[g] = 0xa0000;
    }
    for (int i = 0; top && !open_ram.bytes && i < 8 + BARTFILE_OBJECTS; i++) {
        u32 *const at = i < 8 ? &s->r[i] : &s->object[i - 8];
        if (*at < MEMORY && any() & 3) *at |= top << BARTFILE_LINEAR_BITS;
    }
    if (!(any() & 7)) s->r[2] = (s->r[2] & 0xffff0000) | ((any() & 1 ? BARTFILE_GRAPHICS_PORT : BARTFILE_SEQUENCER_PORT) + (any() & 1));
    t.seed = mix(seed);
    t.faults = (any() & 3) == 0;
    return t;
}

static void set_state(const Start *t)
{
    const AotState *s = &t->s;
    u32 dst = ~0u, src = ~0u;
    if (s->cc_op >= 2 && s->cc_op <= 45) {
        dst = (u32[]){ 0xff, 0xffff, ~0u, ~0u }[(s->cc_op - 2) & 3];
        src = s->cc_op < 6 ? ~0u : dst;
    }
    if (s->cc_op == 1 || s->cc_op == 49) dst = 0;
    if (s->cc_op == 49) src = 0;
    memset(state, 0, sizeof state);
    memcpy(state, s, BARTFILE_MEM);
    set(BARTFILE_STORE_TO, aot_store_to);
    set(36, (s->cc_dst & dst) | (any() & ~dst));
    set(40, (s->cc_src & src) | (any() & ~src));
    set(BARTFILE_MEM, RV_RAM);
    set(BARTFILE_ACCEPTED, ACCEPTED);
    set(BARTFILE_PAGES, PAGES);
    set(BARTFILE_VIDEO, VIDEO);
    set(BARTFILE_PORTS, lent);
    set(BARTFILE_OPEN, open_ram.bytes ? open_ram.from : LINEAR - (top << (BARTFILE_LINEAR_BITS - 9)));
    set(BARTFILE_OPEN_BYTES, open_ram.bytes);
    set(BARTFILE_OPEN_AT, open_ram.bytes || !flat ? RV_RAM : top << BARTFILE_LINEAR_BITS);
    set(BARTFILE_WORDS_MASK, BARTFILE_WHOLE_WORD);
    set(BARTFILE_KNOWN, STATE + BARTFILE_STATE);
    bartfile_forget((u32 *)(state + BARTFILE_STATE), BARTFILE_KNOWN_ROWS);
    memset((u32 *)state + BARTFILE_PATCHED / 4, 0xff, 4 * BARTFILE_PATCHES);
}

static bool live_state(const BartRv *m)
{
    static const u8 home[] = { 9, 18, 19, 20, 21, 22, 23, 24 };
    static const struct { u8 reg, at; } word[] = { { 31, 36 }, { 30, 40 }, { 29, 48 }, { 17, 52 }, { 25, 60 }, { 28, 64 }, { 26, AT_STEPS } };
    bool ok = m->x[8] == STATE && m->x[27] == (flat ? get(BARTFILE_OPEN_AT) : RV_RAM) && m->x[14] == 0xffff && m->x[16] == get(paged ? BARTFILE_PAGES : flat ? BARTFILE_OPEN_BYTES : BARTFILE_STORE_TO) && (paged || m->x[7] == get(flat ? BARTFILE_OPEN : BARTFILE_STORE_FROM)) && m->x[2] == STACK_AT - 64;
    for (int i = 0; i < 8; i++) {
        ok &= flat || !(m->x[home[i]] >> 16);
        memcpy(state + 4 * i, &m->x[home[i]], flat ? 4 : 2);
    }
    for (size_t i = 0; i < sizeof word / sizeof *word; i++) {
        const u32 object = word[i].at == 52 ? 0 : word[i].at == 60 ? 1 : word[i].at == 64 ? 2 : BARTFILE_OBJECTS;
        if (flat && object == 2) ok &= m->x[28] == BARTFILE_WHOLE_WORD;
        else if (flat && object < BARTFILE_OBJECTS) ok &= m->x[word[i].reg] == get(BARTFILE_OBJECT + 4 * object);
        else set(word[i].at, m->x[word[i].reg]);
    }
    return ok;
}

static bool host_registers(const BartRv *m)
{
    bool ok = m->x[2] == STACK_AT;
    for (int i = 8; i < 28; i++) if (i < 10 || i > 17) ok &= m->x[i] == 0xc0de0000 + (u32)i;
    return ok;
}

static void level(void)
{
    memcpy(side[1].memory, side[0].memory, MEMORY);
    memcpy(side[1].video, side[0].video, WINDOW + 4 * VIDEO_CELLS);
}

static bool away_is_right(void)
{
    const AotState *s = (const AotState *)state;
    bool away = false;
    for (int g = 0; g < 6; g++) away |= flat && guarded_segments >> g & 1 && (s->base[g] || s->ok[g][1][2] != 0xfffffffd);
    return away == !!get(BARTFILE_AWAY);
}

static bool rows_match(void)
{
    const bool more = get(BARTFILE_FILLED);
    if ((!more && !filled) || !memcmp(linear[0], linear[1], sizeof linear[0])) return more == filled;
    for (u32 i = 0; i < 2 * BARTFILE_LINEAR_PAGES; i++) {
        const u32 want = linear[0][i >> 1][i & 1], got = linear[1][i >> 1][i & 1], page = top << (BARTFILE_LINEAR_BITS - 12) | i >> 1, slot = page & (BARTFILE_PAGE_TAGS - 1);
        if (want == got) continue;
        if ((want && got) || pages[slot].tag[i & 1] != page || pages[slot].delta != (want | got)) return false;
        if (got ? !more : linear[1][i >> 1][!(i & 1)] != want) return false;
    }
    return true;
}

static bool compare(u32 number, int try, s32 steps, bool loud, unsigned long long count[])
{
    const BartfileBlock *b = &block[number];
    Start t = random_start(b, try);
    if (steps >= 0) t.s.steps = steps;
    AotState s = t.s;
    s.mem = side[0].memory;
    for (int i = 0; i < 2; i++) {
        side[i].seed = t.seed;
        side[i].faults = t.faults ? 3 : 0;
        side[i].calls = side[i].nlog = 0;
    }
    if (patched[number].count && t.s.base[1] + patched[number].at + 4 <= MEMORY)
        for (int i = 0, k = try % (int)(patched[number].count + 1); i < 2; i++)
            memcpy(side[i].memory + t.s.base[1] + patched[number].at, k < (int)patched[number].count ? &patched[number].word[k] : &(u32){ 0xcccccccc }, patched[number].size);
    set_state(&t);
    if (!paged && (try & 15) == 7) {
        AotState trial = s;
        aot_fn[number](&trial, 0);
        for (u32 i = 0; i < side[0].nlog && i < LOGS; i++) {
            const Log *l = &side[0].log[i];
            if (l->op == 22 && l->b <= 4 && plain(l->a) && l->a >> 30 == 0) *tag_of(l->a) = l->a | (l->b >> 1) << 30;
        }
        side[0].calls = side[0].nlog = 0;
        level();
        memcpy(linear[0], linear[1], sizeof linear[0]);
        filled = false;
    }
    const u32 want = aot_fn[number](&s, 0);
    BartRv m;
    stop_at(b, false);
    bool ok = run(&m, b);
    stop_at(b, true);
    u32 got = 99, ip = 0, key = 0;
    if (ok) {
        got = m.x[10];
        ok = host_registers(&m);
        ip = get(32);
        u32 left = 0;
        if (got == AOT_INTERP || got == BARTFILE_RESUME) ip = (u32)bartfile_dos_unit(&program, get(BARTFILE_PC) - RV_SLOT, &left) + (flat ? t.s.rs : 0);
        if (paged && got == AOT_INTERP) {
            set(AT_STEPS, get(AT_STEPS) + left);
            refusals += side[1].nlog == 0;
        }
        if (got == BARTFILE_RESUME) got = AOT_LEAVE;
        const bool spent = paged && s.steps <= 0 && ip == offset(b->key) + (flat ? t.s.rs : 0);
        if (spent && (got == AOT_INTERP || got == AOT_LEAVE) && (want == AOT_INTERP || want == AOT_LEAVE)) got = want;
    } else if (m.pc - RV_SLOT < program.head.bank && at_bank[m.pc - RV_SLOT]) {
        ok = live_state(&m);
        key = block[at_bank[m.pc - RV_SLOT] - 1].key;
        ip = offset(key) + (flat ? t.s.rs : 0);
        got = AOT_CHAIN;
    }
    ok &= got == want && ip == s.eip && (want != AOT_CHAIN || key == block[s.next >> 16].key);
    ok &= !memcmp(state, s.r, sizeof s.r) && get(44) == s.cc_src2 && get(48) == s.cc_op && !memcmp(state + 52, s.base, sizeof s.base);
    const bool away = away_is_right();
    ok &= away;
    ok &= rows_match();
    ok &= aot_cc_all(get(36), get(40), get(44), get(48)) == aot_cc_all(s.cc_dst, s.cc_src, s.cc_src2, s.cc_op);
    ok &= !memcmp(state + 76, s.sel, sizeof s.sel) && get(100) == s.eflags && (s32)get(AT_STEPS) == s.steps && (s32)get(112) == s.df;
    ok &= side[0].nlog == side[1].nlog && !memcmp(side[0].log, side[1].log, sizeof(Log) * (side[0].nlog < LOGS ? side[0].nlog : LOGS));
    const bool memory = !memcmp(side[0].memory, side[1].memory, MEMORY) && !memcmp(side[0].video, side[1].video, WINDOW + 4 * VIDEO_CELLS);
    if (!memory) {
        level();
    }
    if (ok && memory) {
        count[want]++;
        return true;
    }
    if (loud) {
        printf("MISMATCH %04x:%04x try %d C %s %04x, direct %s %04x at %08x, memory %s, accesses %u %u\n", b->key >> 16, b->key & 0xffff, try, exits[want], s.eip,
               got < 4 ? exits[got] : "none", ip, m.pc, memory ? "same" : "differs", side[0].nlog, side[1].nlog);
        if (!away) printf("  the flag for segments that are not flat is %x\n", get(BARTFILE_AWAY));
        for (u32 at = 0; at < 120; at += 4)
            if (at != 32 && at != 104 && ((u32 *)&s)[at / 4] != get(at)) printf("  state+%u C %08x direct %08x\n", at, ((u32 *)&s)[at / 4], get(at));
    }
    return false;
}

typedef struct { u32 bytes, leaves; u8 byte[8], hole[8]; } Shape;

static Shape shape[32];
static u32 nshape;

static bool read_shapes(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    for (Shape s; nshape < 32 && fscanf(f, "%u %u", &s.bytes, &s.leaves) == 2; shape[nshape++] = s) {
        if (s.bytes > 8) return false;
        for (u32 i = 0; i < s.bytes; i++) if (fscanf(f, "%hhx %hhu", &s.byte[i], &s.hole[i]) != 2) return false;
    }
    fclose(f);
    return true;
}

static bool same_state(const AotState *s, s32 steps)
{
    return !memcmp(state, s->r, sizeof s->r) && get(44) == s->cc_src2 && get(48) == s->cc_op && !memcmp(state + 52, s->base, sizeof s->base) &&
           aot_cc_all(get(36), get(40), get(44), get(48)) == aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) && !memcmp(state + 76, s->sel, sizeof s->sel) &&
           get(100) == s->eflags && (s32)get(AT_STEPS) == steps && (s32)get(112) == s->df && side[0].nlog == side[1].nlog &&
           !memcmp(side[0].log, side[1].log, sizeof(Log) * (side[0].nlog < LOGS ? side[0].nlog : LOGS)) && !memcmp(side[0].memory, side[1].memory, MEMORY) &&
           !memcmp(side[0].video, side[1].video, WINDOW + 4 * VIDEO_CELLS);
}

static u32 refer(u32 number, const Start *t, AotState *s)
{
    u32 ret;
    *s = t->s;
    s->mem = side[0].memory;
    side[0].calls = side[0].nlog = 0;
    do ret = aot_fn[number](s, 0);
    while (ret == AOT_CHAIN && s->next >> 16 == number && s->steps > 0);
    return ret;
}

static bool compare_built(u32 number, int try, unsigned long long pieces[2])
{
    enum { PIECES = 100, HELD_CELLS = WINDOW + 4 * VIDEO_CELLS };
    static u8 memory[MEMORY], cells[HELD_CELLS];
    static u32 at[PIECES + 1];
    const BartfileBlock *b = &block[number];
    Start t = random_start(b, try);
    const u32 n = 1 + any() % (t.faults ? 8 : PIECES), near = any() & 7;
    t.s.ram_end = aot_store_to = 0x9fffd;
    t.s.eip = near == 1 ? 0xffff - any() % 300 : 0x400 + any() % 0xec00;
    t.s.base[1] = near == 2 ? 0x9ffff - any() % 300 - t.s.eip : any() % 0x8000 * 16;
    t.s.steps = any() & 3 ? 200 : 1 + (s32)(any() % 100);
    if (any() & 3) t.s.base[0] = 0xa0000;
    if (any() & 3) for (int i = 0; i < 2; i++) *window(&side[i], BARTFILE_WINDOW_WRITE) = VIDEO_CELLS;
    const u32 rows = any() & 3, edge_page = any() % (MEMORY >> 12) << 12, before = (t.s.r[6] & 0xffff) + 0x100;
    for (u32 i = 0; rows && i < MEMORY >> 12; i++) {
        const bool open = rows == 1 ? i >> 5 != 5 : rows == 2 || any() & 1;
        pages[i].tag[0] = open ? i : ~0u;
        pages[i].delta = RV_RAM;
    }
    bool closed = false;
    for (u32 i = t.s.ram_end >> 12; i < MEMORY >> 12; i++) closed |= i >> 5 != 5 && pages[i].tag[0] != i;
    if (any() & 1) t.s.base[3] = any() & 1 ? 0xb0000 - any() % 0x8000 : any() % 0x90000;
    if (any() & 1 && edge_page >= before) t.s.base[3] = edge_page - before + any() % 0x200;
    u32 to = t.s.base[1] + t.s.eip;
    const u32 from = to, back = near == 1 || near == 2 ? 0x400 : 0;
    for (u32 i = 0; i < n; i++) {
        const Shape *one = &shape[any() % (i + 1 < n ? nshape : nshape + 1)];
        while (i + 1 < n && one->leaves) one = &shape[any() % nshape];
        at[i] = to - from;
        for (u32 k = 0; k < 8 && to < MEMORY - 8; k++) side[0].memory[to + k] = one == &shape[nshape] || k >= one->bytes || one->hole[k] ? any() : one->byte[k];
        to += one == &shape[nshape] ? 1 : one->bytes;
    }
    at[n] = to - from;
    if (back) memcpy(side[0].memory + from - back, side[0].memory + from, back);
    level();
    for (int i = 0; i < 2; i++) {
        side[i].seed = t.seed;
        side[i].faults = t.faults ? 3 : 0;
        side[i].calls = side[i].nlog = 0;
    }
    memcpy(memory, side[0].memory, MEMORY);
    memcpy(cells, side[0].video, HELD_CELLS);
    set_state(&t);
    BartRv m;
    stop_at(b, false);
    bool ok = run(&m, b) && host_registers(&m);
    stop_at(b, true);
    const u32 got = m.x[10] == BARTFILE_RESUME ? AOT_LEAVE : m.x[10], done = (u32)(t.s.steps - (s32)get(AT_STEPS)), ip = get(32) - t.s.eip;
    const bool stopped = got == AOT_LEAVE && (s32)get(AT_STEPS) <= 0;
    const u32 piece = got == AOT_INTERP ? done - 1 : done;
    pieces[0] += done;
    pieces[1] += stopped;
    AotState s;
    t.s.eip -= back;
    const u32 want = refer(number, &t, &s);
    bool same = want == got && same_state(&s, s.steps) && (got == AOT_INTERP ? piece <= n && ip == at[piece] : get(32) == s.eip || (back && stopped && get(32) == s.eip + back));
    t.s.steps += 100;
    for (int cut = 0; cut < 2 && !same && (back || closed || side[1].nlog || memcmp(side[1].video + BARTFILE_WINDOW_LATCH, cells + BARTFILE_WINDOW_LATCH, 4)) && (got == AOT_INTERP || stopped) && piece <= n && (s32)get(AT_STEPS) > -16; cut++) {
        u8 was[8], *const stop = side[0].memory + from - back + at[piece];
        memcpy(side[0].memory, memory, MEMORY);
        memcpy(side[0].video, cells, HELD_CELLS);
        memcpy(was, stop, sizeof was);
        if (cut) memset(stop, 0xff, sizeof was);
        const bool ended = refer(number, &t, &s) == AOT_LEAVE;
        if (cut) memcpy(stop, was, sizeof was);
        same = ended ? !cut && stopped && get(32) == s.eip && same_state(&s, s.steps - 100) : ip == at[piece] && same_state(&s, s.steps - 100 + stopped);
    }
    ok &= same;
    level();
    if (!ok) printf("MISMATCH built code at %05x try %d C %s, direct %s after %u of %u pieces at %04x, pc %08x\n", from, try, exits[want & 3], got < 4 ? exits[got] : "none", done, n, get(32), m.pc);
    return ok;
}

static bool leaves_at_start(const BartfileBlock *b, s32 steps, bool accept)
{
    u8 was[BARTFILE_STATE];
    BartRv m;
    for (u32 at = 0; at < BARTFILE_DIRECT; at += 4) set(at, any());
    if (flat) flat_start((AotState *)state);
    set(AT_STEPS, (u32)steps);
    set(BARTFILE_MEM, RV_RAM);
    set(BARTFILE_ACCEPTED, ACCEPTED);
    memcpy(was, state, sizeof was);
    accepted[b->function] = accept;
    stop_at(b, false);
    const bool ended = run(&m, b);
    stop_at(b, true);
    accepted[b->function] = 1;
    return ended && m.x[10] == BARTFILE_RESUME && ip_at(get(BARTFILE_PC) - RV_SLOT) == offset(b->key) &&
           !memcmp(was, state, BARTFILE_DIRECT);
}

static int shadow(const BartfileBlock *b, const BartfileBlock *next, int try, s32 steps)
{
    Start t = random_start(b, try);
    BartRv m;
    t.s.steps = steps;
    side[1].seed = t.seed;
    side[1].faults = 0;
    side[1].calls = side[1].nlog = 0;
    set_state(&t);
    stop_at(b, false);
    if (next->checked) ops[next->bank / 2] = (RvOp){ .op = RV_BAD };
    const bool ended = run(&m, b);
    stop_at(b, true);
    stop_at(next, true);
    level();
    if (!ended) return (m.pc - RV_SLOT == (next->checked ? behind_check(next) : next->bank) || (!next->checked && m.pc - RV_SLOT == quick_entry(next))) && (s32)m.x[26] <= 0 ? 1 : -1;
    return m.x[10] == AOT_INTERP && ip_at(get(BARTFILE_PC) - RV_SLOT) != offset(next->key) ? 0 : -1;
}

static bool interprets_without(const BartfileBlock *b, int g, bool base)
{
    if ((g == 0 || g == 3) && !needs(b, g)) return true;
    u8 was[BARTFILE_STATE];
    BartRv m;
    Start t = random_start(b, g);
    if (base) t.s.base[g] = 0x10;
    else open_segment(&t.s, g, 0xfffffffe);
    set_state(&t);
    memcpy(was, state, sizeof was);
    side[1].nlog = 0;
    stop_at(b, false);
    const bool ended = run(&m, b);
    stop_at(b, true);
    level();
    return ended && host_registers(&m) && m.x[10] == AOT_INTERP && ip_at(get(BARTFILE_PC) - RV_SLOT) == offset(b->key) && !side[1].nlog &&
           !memcmp(was, state, BARTFILE_DIRECT);
}

typedef struct { u32 function, from, to; } Span;

static int by_place(const void *a, const void *b)
{
    const Span *x = a, *y = b;
    if (x->function != y->function) return x->function < y->function ? -1 : 1;
    return x->from < y->from ? -1 : x->from > y->from;
}

static u32 check_functions(const struct cle_file *c, const char *path)
{
    static Span span[1 << 17];
    u32 n = 0, bad = 0, key, at = 0;
    FILE *f = fopen(path, "r");
    if (!f) exit(2);
    for (Span s; n < 1 << 17 && fscanf(f, "%x %x %x", &key, &s.from, &s.to) == 3; n++) {
        BartfileBlock b;
        s.function = bartfile_dos_find(&program, key, &b) ? b.function : ~0u;
        span[n] = s;
    }
    fclose(f);
    qsort(span, n, sizeof *span, by_place);
    for (u32 function = 0; function < program.head.nfunction; function++) {
        u32 crc = 0, end = 0;
        for (; at < n && span[at].function == function; at++) {
            u32 from = span[at].from, image = 0;
            for (u32 i = 1; i < from >> (flat ? 20 : 16); i++) image += cle_u32(c->segment + 4 * (i - 1));
            if (from < end) from = end;
            if (span[at].to <= from) continue;
            end = span[at].to;
            crc = cle_crc32(crc, c->image + image + offset(from), end - from);
        }
        bad += crc != bartfile_dos_crc(&program, function) || !bartfile_dos_same(&program, function, c->image, c->size, (u32[BARTFILE_OBJECTS]){ 0 });
    }
    return bad + (at != n);
}

static u32 sum_in_parts(u32 function, const u8 *there, const u32 *moved)
{
    u32 crc = 0, from, bytes;
    for (BartfileRanges r = bartfile_dos_ranges(&program, function); bartfile_dos_range(&r, &from, &bytes);)
        for (u32 n; bytes; from += n, bytes -= n) {
            n = bytes > 61 ? 61 : bytes;
            if (n < bytes) n -= bartfile_dos_split(&program, from + n);
            crc = bartfile_dos_sum(&program, crc, from, n, there, moved);
        }
    return crc;
}

static u32 check_program(const struct cle_file *c)
{
    static const u32 paragraph[] = { 0x1234 }, object[BARTFILE_OBJECTS] = { 0x458000, 0x1fffffff, 0x7f0010, 0x89abcdef };
    const u32 size = c->origin + c->size, *moved = flat ? object : paragraph;
    u8 *there = calloc(1, size + 1);
    u32 bad = 0;
    memcpy(there + c->origin, c->image, c->size);
    for (u32 i = 0; i < c->nfixup; i++) {
        const u8 *fixup = c->fixup + (flat ? 8 : 4) * (size_t)i;
        const u32 site = flat ? cle_u32(fixup + 4) : CLE_SITE(2, false, 0), width = CLE_SITE_WIDTH(site);
        u8 *at = there + c->origin + cle_u32(fixup);
        u32 v = 0;
        if (CLE_SITE_RELATIVE(site) || CLE_SITE_TARGET(site) >= BARTFILE_OBJECTS) continue;
        for (u32 k = 0; k < width; k++) v |= (u32)at[k] << 8 * k;
        v += moved[CLE_SITE_TARGET(site)];
        for (u32 k = 0; k < width; k++) at[k] = (u8)(v >> 8 * k);
    }
    for (u32 i = 0; flat && i < c->nsegment; i++)
        for (u32 k = 0, at, value; k < BARTFILE_OBJECTS; k++)
            if (bartfile_dos_anchor(&program, i, k, &at, &value) && cle_u32(there + at) - value != moved[k]) bad++;
    for (u32 f = 0; f < program.head.nfunction; f++) {
        if (!bartfile_dos_same(&program, f, there, size, moved)) bad++;
        if (flat && sum_in_parts(f, there, moved) != bartfile_dos_crc(&program, f)) bad++;
        u32 from = 0, bytes = 0;
        for (BartfileRanges r = bartfile_dos_ranges(&program, f); bartfile_dos_range(&r, &from, &bytes););
        if (!bytes) continue;
        u8 *at = there + from + bytes - 1;
        *at ^= 1;
        if (bartfile_dos_same(&program, f, there, size, moved)) bad++;
        *at ^= 1;
    }
    free(there);
    return bad;
}

enum { ANYWHERE = -1, NOWHERE = -2, IN_RUN = 100, IN_LOOP = 1000, IN_TWIN = 2000, LOOPED = 7 };

static int plant_at(u32 to)
{
    const bool wide = (bank[to] & 3) == 3;
    const u32 nop = wide ? 0x13 : 1;
    memcpy(bank + to, &nop, wide ? 4 : 2);
    return ANYWHERE;
}

static u32 width_at(u32 at) { return (bank[at] & 3) == 3 ? 4 : 2; }

static u32 loop_back(u32 from)
{
    for (u32 at = from, over = 0; at < program.head.bank; at += width_at(at)) {
        const u32 w = le_word(bank + at);
        const RvOp op = (w & 3) == 3 ? rv_wide(w) : rv_narrow((u16)w);
        if ((op.op == RV_JAL && !op.rd && at != over) || (at != from && at_bank[at])) return 0;
        if (op.op < RV_BEQ || op.op > RV_BGEU) continue;
        const u32 to = at + op.imm, check = to < at ? le_word(bank + to) : 0;
        if (to >= from && ((check & 0x1fff07f) == 0x01a05063 || (check & 0x1fff07f) == 0x01a04063)) return at;
        if (op.imm == 8) over = at + 4;
    }
    return 0;
}

static bool loops(const BartfileBlock *b)
{
    const u32 body = quick_body(b);
    return body && loop_back(body);
}

static u32 open_twin(u32 body)
{
    const u32 w = le_word(bank + body) & 0x1fff07f;
    u32 at = 0, to = w == 0x81063 ? body + rv_wide(le_word(bank + body)).imm : w == 0x80063 ? body + 4 : 0;
    while (to && (to = jump_at(to))) at = to;
    return at < program.word[BARTFILE_STUBS] ? 0 : at;
}

static int plant_in_loop(int number, bool open)
{
    for (u32 i = 0; i < program.nentry; i++) {
        const u32 body = quick_body(&block[i]), from = body && open ? open_twin(body) : body, at = from ? loop_back(from) : 0;
        if (!at || --number) continue;
        const bool wide = width_at(at) == 4;
        const u32 was = le_word(bank + at), to = (wide ? rv_wide(was) : rv_narrow((u16)was)).imm + 2;
        const u32 w = wide ? (was & 0x01fff07f) | (to >> 12 & 1) << 31 | (to >> 5 & 63) << 25 | (to >> 1 & 15) << 8 | (to >> 11 & 1) << 7
                           : (was & 0xe383) | (to >> 8 & 1) << 12 | (to >> 3 & 3) << 10 | (to >> 6 & 3) << 5 | (to >> 1 & 3) << 3 | (to >> 5 & 1) << 2;
        memcpy(bank + at, &w, wide ? 4 : 2);
        return (int)i;
    }
    return NOWHERE;
}

static int plant_in_run(int number, bool way_back)
{
    u32 last = 0;
    for (u32 pc = block[0].bank; pc < program.word[BARTFILE_BODIES]; pc += 2) {
        const u32 to = (half_at(pc) & 0xfff) == 0xef ? called_at(pc) : 0;
        if (to < program.word[BARTFILE_STUBS] || to >= program.head.bank || to == last) continue;
        last = to;
        if (--number) continue;
        if (!way_back) return plant_at(to);
        for (u32 at = to; at + 4 <= program.head.bank; at += (bank[at] & 3) == 3 ? 4 : 2) {
            u32 w = le_word(bank + at);
            if ((w & 0xfffff) != 0x8067) continue;
            w += 2u << 20;
            memcpy(bank + at, &w, 4);
            return ANYWHERE;
        }
    }
    return NOWHERE;
}

static int plant(int number)
{
    if (number < -IN_LOOP) return plant_in_loop(-number % IN_LOOP, number < -IN_TWIN);
    if (number < 0) return plant_in_run(-number % IN_RUN, number < -IN_RUN);
    for (u32 pc = behind_check(&block[0]); !program.nbody && pc < program.word[BARTFILE_BODIES]; pc += (bank[pc] & 3) == 3 ? 4 : 2) if (!--number) return plant_at(pc);
    for (u32 pc = block[0].bank; pc < program.word[BARTFILE_BODIES]; pc += 2) {
        const u32 to = called_at(pc);
        if (to < program.word[BARTFILE_BODIES] || to >= program.word[BARTFILE_STUBS] || --number) continue;
        return plant_at(to);
    }
    return NOWHERE;
}

int main(int argc, char **argv)
{
    if (argc != 13) return 2;
    size_t size, length;
    u8 *data = read_file(argv[1], &size), *cle = read_file(argv[2], &length);
    struct cle_file c;
    const int part = atoi(argv[4]), parts = atoi(argv[5]), tries = atoi(argv[6]), every = atoi(argv[7]);
    const int planted = atoi(argv[8]);
    const char *why = data ? bartfile_dos_read(data, size, &program) : "cannot read the Bartfile";
    if (!why) why = cle ? cle_file_read(cle, length, &c) : "cannot read the CLE file";
    if (why) {
        printf("%s\n", why);
        return 2;
    }
    const u32 n = program.nentry;
    u32 found = 0;
    block = calloc(n, sizeof *block);
    BartfileWalk w = bartfile_dos_walk(&program);
    for (BartfileBlock b; bartfile_dos_next(&program, &w, &b);) if (!b.inner) block[found++] = b;
    flat = c.layout == CLE_LAYOUT_FLAT32;
    guarded_segments = (u32)atoi(argv[10]);
    paged = atoi(argv[11]);
    bool complete = true;
    u32 *steps = calloc(n, sizeof *steps), *bytes = calloc(n, sizeof *bytes), *after = calloc(n, sizeof *after);
    patched = calloc(n, sizeof *patched);
    FILE *keys = fopen(argv[3], "r");
    if (!keys) return 2;
    for (u32 i = 0, key; i < n; i++) {
        complete &= fscanf(keys, "%x %u %x %u", &key, &steps[i], &after[i], &bytes[i]) == 4 && key == block[i].key;
        complete &= fscanf(keys, "%x %u %u", &patched[i].at, &patched[i].size, &patched[i].count) == 3 && patched[i].size <= 4 && patched[i].count <= 4;
        for (u32 k = 0; complete && k < patched[i].count; k++) complete &= fscanf(keys, "%x", &patched[i].word[k]) == 1;
    }
    fclose(keys);
    complete &= read_shapes(argv[12]);
    if (!complete) {
        printf("the blocks of the Bartfile are not the blocks of the Translation IR\n");
        return 1;
    }
    bank = malloc(program.head.bank);
    memcpy(bank, program.bank, program.head.bank);
    for (u32 i = 0; i < 16; i++) memcpy(bank + BARTFILE_ABI_OFFSET + 4 * i, &(u32){ RUNTIME + 16 * i }, 4);
    accepted = malloc(program.head.nfunction);
    memset(accepted, 1, program.head.nfunction);
    ops = calloc(program.head.bank / 2 + 1, sizeof *ops);
    at_bank = calloc(program.head.bank, sizeof *at_bank);
    for (u32 i = 0; i < n; i++) {
        const BartfileBlock *b = &block[i];
        at_bank[b->bank] = at_bank[behind_check(b)] = i + 1;
        stop_at(b, true);
        const u32 quick_at = quick_entry(b);
        if (quick_at) at_bank[quick_at] = i + 1;
    }
    for (int i = 0; i < 2; i++) {
        side[i].memory = malloc(MEMORY);
        side[i].video = calloc(1, WINDOW + 4 * VIDEO_CELLS);
    }
    seed = 12345 + (u64)part;
    for (u32 at = 0; at < MEMORY; at += 4) memcpy(side[0].memory + at, &(u32){ any() & 1 ? !flat ? any() : any() & 3 ? any() % 0x90000 & ~3u : OFTEN : any() & 1 ? any() : any() & 0x00ff00ff }, 4);
    for (u32 i = 0; i < VIDEO_CELLS; i++) *cell(&side[0], i) = any();
    level();

    unsigned long long count[4] = { 0 }, runs = 0, bad = 0;
    unsigned long long pieces[2] = { 0 };
    u32 shadows = 0, native = 0, joined = 0;
    u32 blocks = 0, heads = 0, guards = 0, shown = 0, stacks = 0, returns = 0;
    const int only = planted ? plant(planted) : ANYWHERE;
    if (only == NOWHERE) printf("NOTHING PLANTED\n");
    for (u32 i = (u32)part; i < n; i += (u32)parts) {
        const BartfileBlock *b = &block[i];
        if (only != ANYWHERE && only != (int)i) continue;
        on_any_stack = flat && guarded_segments >> 2 & 1 && !b->interpreted && !interprets_without(b, 2, false) && !interprets_without(b, 2, true);
        own_stack = on_any_stack;
        for (int t = 0; on_any_stack && t < tries; t++, runs++) {
            if (compare(i, t, -1, shown < 3, count)) continue;
            bad++;
            shown++;
        }
        own_stack = false;
        stacks += on_any_stack;
        if (i / (u32)parts % (u32)every) continue;
        blocks++;
        block_bytes = bytes[i];
        const int more = paged && !b->interpreted && steps[i] ? (int)steps[i] + 2 : only != ANYWHERE || loops(b) ? LOOPED * tries : 0;
        for (int t = 0; t < tries + more; t++, runs++) {
            if (compare(i, t, t < tries || !paged ? -1 : t - tries, shown < 3, count)) continue;
            bad++;
            shown++;
        }
        for (int t = 0; nshape && b->key == BARTFILE_BUILT && t < 100 * tries; t++, runs++) bad += !compare_built(i, t, pieces);
        if (after[i]) {
            BartfileBlock there;
            const BartfileBlock *next = bartfile_dos_find(&program, after[i], &there) ? &there : NULL;
            u32 through = 0;
            for (int t = 0; t < tries; t++, runs++) {
                const int how = next ? shadow(b, next, t, (s32)steps[i]) : -1;
                through += how > 0;
                if (how >= 0) continue;
                printf("MISMATCH %08x lets an interrupt in before %08x\n", b->key, after[i]);
                bad++;
                break;
            }
            shadows++;
            native += through != 0;
            joined += through;
        }
        for (int g = 0; flat && g < 6; g++) {
            if (blocks % 16 || (g == 2 && on_any_stack) || !(guarded_segments >> g & 1) || (interprets_without(b, g, false) && interprets_without(b, g, true))) continue;
            printf("MISMATCH %08x runs with a limit or a base in segment %d\n", b->key, g);
            bad++;
        }
        if (!b->checked) continue;
        heads++;
        if (!leaves_at_start(b, 0, true) || !leaves_at_start(b, -1, true)) {
            printf("MISMATCH %08x does not leave without steps\n", b->key);
            bad++;
        }
        if (called_at(b->bank + 2 * !!mark_of(b)) != program.word[BARTFILE_GUARD]) continue;
        guards++;
        if (!leaves_at_start(b, 1, false)) {
            printf("MISMATCH %08x runs in a changed function\n", b->key);
            bad++;
        }
    }
    for (int t = 0; flat && t < 100 * tries; t++) bad += near_misses(1000000 * part + t);
    for (u32 i = 0; flat && i < n; i++) {
        const u8 *image = c.image;
        for (u32 k = 1; k < block[i].key >> 20; k++) image += cle_u32(c.segment + 4 * (k - 1));
        returns += block[i].interpreted && image[offset(block[i].key)] == 0xcf;
    }
    const u32 changed = part || planted ? 0 : (c.layout != CLE_LAYOUT_REAL_MODE ? check_functions(&c, argv[9]) : 0) + (c.layout == CLE_LAYOUT_SEGMENTS16 ? 0 : check_program(&c));
    if (changed) printf("MISMATCH %u function checksums\n", changed);
    printf("RESULT %u %llu %llu %u %u %llu %llu %llu %u %u %u %llu %llu %u %u %llu %llu %llu %llu %llu %llu %llu %llu %llu %u %u\n", blocks, runs, bad + changed, heads, guards, count[3], count[1], count[2], shadows, native, joined,
           crossings, refusals, stacks, returns, tags, straight, beyond, ranges[1], ranges[0], pieces[0], pieces[1], quick_runs[0], quick_runs[0] + quick_runs[1], served, points);
    return bad + changed != 0;
}
