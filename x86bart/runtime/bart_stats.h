#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BART_EXITS(X) \
    X(INTERRUPT, "interrupt", "Interrupt, handler has no Bartfile") \
    X(NO_ENTRY, "no_entry", "No entry at that address") \
    X(BARRED, "entry_barred", "Entry barred by the trap flag or the HMA") \
    X(CHANGED, "code_not_accepted", "Code bytes not accepted") \
    X(REAL, "no_bartfile_real", "No Bartfile, real mode") \
    X(V86, "no_bartfile_v86", "No Bartfile, V86") \
    X(RING0_16, "no_bartfile_16_ring0", "No Bartfile, 16-bit ring 0") \
    X(RING3_16, "no_bartfile_16_ring3", "No Bartfile, 16-bit ring 3") \
    X(RING0_32, "no_bartfile_32_ring0", "No Bartfile, 32-bit ring 0") \
    X(RING3_32, "no_bartfile_32_ring3", "No Bartfile, 32-bit ring 3") \
    X(REFUSED, "refused_other", "Instruction refused, other") \
    X(REFUSED_INT, "refused_int", "Instruction refused, INT") \
    X(REFUSED_PORT, "refused_port", "Instruction refused, port") \
    X(REFUSED_STRING, "refused_string", "Instruction refused, string") \
    X(REFUSED_SEGMENT, "refused_segment", "Instruction refused, segment load") \
    X(REFUSED_FAR, "refused_far", "Instruction refused, far transfer") \
    X(REFUSED_FLAGS, "refused_flags", "Instruction refused, POPF, CLI or STI") \
    X(REFUSED_CODE, "refused_code_store", "Instruction refused, store into translated code")

enum {
#define X(id, key, text) BART_EXIT_##id,
    BART_EXITS(X)
#undef X
    BART_EXIT_KINDS,
    BART_SITE_SETS = 64,
    BART_SITE_WAYS = 4,
    BART_SITES = BART_SITE_SETS * BART_SITE_WAYS,
    BART_TOP = 32,
    BART_PANEL_TOP = 16,
    BART_PROGRAMS = 32,
    BART_NAME = 24,
    BART_IRQS = 16,
    BART_NO_OWNER = 255,
    BART_JSON_BYTES = 16384
};

typedef struct {
    uint32_t at, count, inherited;
    uint8_t reason, owner;
    uint16_t spare;
} BartSite;
_Static_assert(sizeof(BartSite) * BART_SITE_WAYS == 64, "one set is one cache line");

typedef struct {
    BartSite site[BART_SITES] __attribute__((aligned(64)));
    uint32_t reason[BART_EXIT_KINDS], work[BART_EXIT_KINDS], irq[BART_IRQS];
    uint32_t native, interpreted, deadlines, waits, lookups, video, linear_clears, unloads, read_bytes, load_us, depth, refused;
    uint32_t mark_cycle, mark_native, stop_at;
    uint8_t mark, stop_owner, stop_open, refusal;
} BartLive;

typedef struct {
    char name[BART_NAME];
    uint64_t instructions;
    uint32_t functions, code, crc, program_crc;
    uint8_t loaded;
} BartProgram;

typedef struct {
    uint64_t uptime_ms, since_ms;
    uint64_t translated, interpreted, entries, inside, outside, changed, overwritten, maps, maps_refused, checks, page_flips;
    uint64_t cycles, retired, deadlines, waits, lookups, video, linear_clears, unloads, read_bytes, load_us, exits;
    uint64_t reason[BART_EXIT_KINDS], work[BART_EXIT_KINDS], irq[BART_IRQS];
    uint32_t clears, depth, ram_window, store_window, arena_used, arena_size, found, refused, loaded, programs, sites;
    uint8_t paging;
    BartSite site[BART_TOP];
    BartProgram program[BART_PROGRAMS];
} BartCopy;

typedef struct {
    atomic_uint turn;
    BartCopy copy;
} BartPublished;

static inline void bart_exit_work(BartLive *l, uint32_t cycle, uint32_t native)
{
    const int32_t clocks = (int32_t)((cycle - l->mark_cycle) - (native - l->mark_native));
    if (l->mark && clocks > 0) l->work[l->mark - 1] += (uint32_t)clocks;
    l->mark_cycle = cycle;
    l->mark_native = native;
}

static inline void bart_exit(BartLive *l, uint32_t at, uint32_t reason, uint32_t owner, uint32_t cycle, uint32_t native)
{
    BartSite *const set = &l->site[(at * 0x9E3779B1u) >> 26 << 2], *least = set;
    bart_exit_work(l, cycle, native);
    l->mark = (uint8_t)(reason + 1);
    l->reason[reason]++;
    for (int i = 0; i < BART_SITE_WAYS; i++) {
        if (set[i].at == at && set[i].count) {
            set[i].count += set[i].count != 0xffffffffu;
            set[i].reason = (uint8_t)reason;
            set[i].owner = (uint8_t)owner;
            return;
        }
        if (set[i].count < least->count) least = &set[i];
    }
    *least = (BartSite){ at, least->count + (least->count != 0xffffffffu), least->count, (uint8_t)reason, (uint8_t)owner, 0 };
}

static inline uint32_t bart_sites_top(const BartSite *site, BartSite *top, uint32_t most)
{
    uint32_t n = 0;
    for (const BartSite *s = site; s < site + BART_SITES; s++) {
        if (!s->count || (n == most && s->count <= top[n - 1].count)) continue;
        uint32_t i = n < most ? n++ : n - 1;
        for (; i && top[i - 1].count < s->count; i--) top[i] = top[i - 1];
        top[i] = *s;
    }
    return n;
}

static inline BartCopy *bart_publish_begin(BartPublished *p)
{
    atomic_store_explicit(&p->turn, atomic_load_explicit(&p->turn, memory_order_relaxed) + 1, memory_order_seq_cst);
    return &p->copy;
}

static inline void bart_publish_end(BartPublished *p)
{
    atomic_store_explicit(&p->turn, atomic_load_explicit(&p->turn, memory_order_relaxed) + 1, memory_order_seq_cst);
}

static inline bool bart_copy_read(BartPublished *p, BartCopy *out)
{
    const unsigned turn = atomic_load_explicit(&p->turn, memory_order_seq_cst);
    if (turn & 1) return false;
    memcpy(out, &p->copy, sizeof *out);
    return atomic_load_explicit(&p->turn, memory_order_seq_cst) == turn;
}

bool bart_stats_read(BartCopy *out);
unsigned bart_stats_clear(void);
void bart_count_irq(int irq, unsigned serviced);
size_t bart_stats_json(const BartCopy *c, const char *firmware, char *json, size_t capacity);
size_t bart_stats_panel(const BartCopy *c, char *json, size_t capacity);
