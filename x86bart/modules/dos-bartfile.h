#pragma once
#include "bartfile-arena.h"
#ifdef BUILD_ESP32
#include "esp_attr.h"
#ifndef BART_COLD
#define BART_COLD EXT_RAM_BSS_ATTR
#endif
#else
#define BART_COLD
#endif

enum { PROGRAM_IDLE = 1 << 22, PROGRAM_COPIES = 3, PROGRAM_WAIT = 1 << 20, PROGRAM_SLEEP = 1 << 20, PROGRAM_BURST = 64, PROGRAM_KNOWN = 32, PROGRAM_LEAST = 8, PROGRAM_SIGNS = 32, PROGRAM_TRIES = 16, PROGRAM_PAUSE = 256, PROGRAM_PATCHES = 4, PROGRAM_OWNERS = 6, PROGRAM_PATCH = 128, PROGRAM_PROOFS = 256, PROGRAM_PROOF_WAYS = 4, PROGRAM_PROOF_SHARE = 4, PROGRAM_PRICE = 4, PROGRAM_LOST = 8 };
enum { PROGRAM_MARKS = 512, PROGRAM_MARK_LEAST = 5, PROGRAM_MARK_MOST = 256, PROGRAM_AGAIN = 1 << 16, PROGRAM_WINDOW = 0x400000 };
enum { PROGRAM_SLOTS = 24, PROGRAM_SELECTORS = 128, PROGRAM_SPANS = 256, PROGRAM_MISSES = 256, PROGRAM_PLAIN_SETS = 64, PROGRAM_PLAIN_WAYS = 4, PROGRAM_SEEN = 64, PROGRAM_LATELY = 1 << 22, PROGRAM_TRUST = 1 << 12, PROGRAM_MEMORY = 1 << 30, PROGRAM_WANTS = 4, PROGRAM_STORES = 8, PROGRAM_APARTS = 80, PROGRAM_GAPS = 32, PROGRAM_HOMES = 32, PROGRAM_HOME = 6, PROGRAM_SPARE = 64, PROGRAM_ROWS = BARTFILE_KNOWN_ENTRIES + 2 * PROGRAM_APARTS };

typedef struct {
    u32 from, crc, size;
    u16 segment, bytes;
} ProgramSign;

typedef struct {
    u32 from;
    u16 function[PROGRAM_OWNERS];
    u8 bytes, n, good, first, last, was[PROGRAM_PATCH];
} ProgramPatch;

typedef struct {
    u16 function, first, last;
    u8 tries;
} ProgramProof;

typedef struct {
    u32 origin, start, size, limit, gen, turn, frame, function, functions, known, known_turn, object[BARTFILE_OBJECTS];
    bool placed, user;
} ProgramPlace;

typedef struct DosProgram {
    struct DosProgram *next;
    struct ProgramSlot *slot;
    struct { u32 lo, n; } want[PROGRAM_WANTS];
    u32 ran, lately, native, missed;
    struct DosProgram *flat;
    char path[96];
    BartfileHeader head;
    u32 tried, wait, kind, base, size, nblock, nfunction, nsign, code, room, price, wants, stride, ask;
    unsigned long long retired, since;
    u8 index;
    const ProgramSign *met;
    ProgramSign sign[];
} DosProgram;

typedef struct ProgramSlot {
    BartfileProgram file;
    DosProgram *owner;
    ProgramPatch *patch;
    u8 *accepted;
    ProgramProof *proof;
    ProgramPlace *place;
    u32 *frame;
    struct ProgramSlot *first_slot;
    struct { u16 from, to; } *owner_of;
    u32 rs, epoch, used, origin, segment, lo, n, turn, copies, dropped, losts, proven, beside, paid, pages[8], places, *patched, *reach, reach_gen, reach_cpl;
    u64 reached;
    struct { u16 from, to; } lost[PROGRAM_LOST + 1];
    bool awake, stored;
} ProgramSlot;

typedef struct {
    u32 base, limit, cr3, tried, wait, scanned, at, seen;
    ProgramSlot *slot;
    DosProgram *owner;
    const ProgramSign *sign;
    u16 sel, segment : 15, known : 1;
} ProgramSelector;

typedef struct {
    u32 lo, n;
    ProgramSlot *slot;
    u32 segment;
} ProgramSpan;

typedef struct {
    u32 ip, cr3, tried;
} ProgramMiss;

typedef struct {
    u32 key, seen;
    DosProgram *owner;
    const ProgramSign *sign;
} ProgramPlain;

static DosProgram *programs, *program_flats, *program_active;
typedef struct {
    ProgramSlot slot[PROGRAM_SLOTS];
    ProgramSelector selector[PROGRAM_SELECTORS];
    ProgramSpan span[PROGRAM_SPANS];
    ProgramMiss miss[PROGRAM_MISSES];
    ProgramPlain plain[PROGRAM_PLAIN_SETS * PROGRAM_PLAIN_WAYS];
} ProgramTables;

static ProgramSlot *program_slot, *program;
static ProgramSelector *program_selector;
static ProgramSpan *program_span;
static ProgramMiss *program_miss;
static ProgramPlain *program_plain;
static ProgramSlot *program_loading, *program_patched;
static u32 (*program_linear)[2], *program_tag;
static bool program_tags_clear;
static u32 program_arena = ARENA_PAGES, program_spans, program_writes_seen, program_native, program_tick, program_places = 1, program_frames;
static bool program_room_known, program_paragraphs, program_segments, program_stepping, program_spans_paged;

bool bartfile_open(const char *path, BartfileProgram *out);
void bartfile_begin(const char *path, const BartfileProgram *room);
bool bartfile_ready(void);
void bartfile_wait(void);
bool bartfile_take(BartfileProgram *out);
bool bartfile_map(BartfileProgram *p, uint32_t at, const void *const *abi, size_t calls);
void bartfile_close(BartfileProgram *p);

static void program_place(ProgramTables *t)
{
    program = program_slot = t->slot;
    program_selector = t->selector;
    program_span = t->span;
    program_miss = t->miss;
    program_plain = t->plain;
}

#ifdef BUILD_ESP32
_Static_assert(offsetof(DosProgram, missed) < 64, "a pass reads one line of a known program");
_Static_assert(sizeof(ProgramTables) <= ARENA_PAGE / 2, "the tables fit beside the arena");
size_t bart_tables_size(void) { return sizeof(ProgramTables); }
void bart_tables_bind(void *memory, void *linear)
{
    program_place(memory);
    program_linear = linear;
    if (linear) memset(linear, 0, BARTFILE_LINEAR_PAGES * sizeof *program_linear);
}
_Static_assert(BARTFILE_LINEAR_PAGES * sizeof *program_linear <= ARENA_FROM - ARENA_GRAIN, "the linear pages fit before the first program");
#else
static __attribute__((constructor)) void program_tables_bind(void)
{
    static ProgramTables tables;
    static u32 linear[BARTFILE_LINEAR_PAGES][2];
    program_place(&tables);
    program_linear = linear;
}
#endif

static bool program_recent(u32 now, u32 then, u32 cycles) { return now - then + 1 <= cycles; }

static ProgramSelector *program_selector_of(u32 sel, bool real)
{
    ProgramSelector *const k = &program_selector[(real ? sel ^ sel >> 8 : sel >> 3) & (PROGRAM_SELECTORS - 1)], *const other = &program_selector[(sel * 0x9e3779b1u >> 16) & (PROGRAM_SELECTORS - 1)];
    if (k->sel == sel && !k->limit == real) return k;
    return (other->sel == sel && !other->limit == real) || k->known ? other : k;
}

static bool program_waits(const DosProgram *c, u32 now) { return c->tried && program_recent(now, c->tried, c->wait); }

static u32 program_until(const DosProgram *c, u32 now, u32 most)
{
    const u32 left = c->tried + c->wait - now;
    return left < most ? left : most;
}

static void program_ask_again(void)
{
    for (int i = 0; i < PROGRAM_SELECTORS; i++) if (!program_selector[i].slot) program_selector[i] = (ProgramSelector){ 0 };
    memset(program_miss, 0, PROGRAM_MISSES * sizeof *program_miss);
    memset(program_plain, 0, PROGRAM_PLAIN_SETS * PROGRAM_PLAIN_WAYS * sizeof *program_plain);
    for (DosProgram *c = programs; c; c = c->next) c->tried = 0;
}

static void program_ask_waiting(void)
{
    for (ProgramSelector *k = program_selector; k < program_selector + PROGRAM_SELECTORS; k++) if (!k->slot && k->segment) k->known = false;
    for (ProgramMiss *m = program_miss; m < program_miss + PROGRAM_MISSES; m++) if (m->tried & 1) *m = (ProgramMiss){ 0 };
    for (ProgramPlain *p = program_plain; p < program_plain + PROGRAM_PLAIN_SETS * PROGRAM_PLAIN_WAYS; p++) if (p->key >> 25 == (1u << 6 | 1)) p->key = 0;
    for (DosProgram *c = programs; c; c = c->next) c->tried = 0;
}

static void program_ask_range(u32 lo, u32 n)
{
    if (!n) return;
    for (ProgramSelector *k = program_selector; k < program_selector + PROGRAM_SELECTORS; k++) if (!k->slot && (k->base - lo < n || lo - k->base <= k->limit)) k->known = false;
    for (ProgramMiss *m = program_miss; m < program_miss + PROGRAM_MISSES; m++) if (m->ip - lo < n) *m = (ProgramMiss){ 0 };
    for (ProgramPlain *p = program_plain; p < program_plain + PROGRAM_PLAIN_SETS * PROGRAM_PLAIN_WAYS; p++) if ((p->key >> 16 & 511) - (lo >> 12) <= ((lo + n - 1) >> 12) - (lo >> 12)) p->key = 0;
}

static void program_ask_places(const ProgramSlot *s)
{
    for (u32 i = 0; s->place && i < s->file.head.nsegment; i++) if (s->place[i].placed) program_ask_range(s->place[i].origin + s->place[i].start, s->place[i].size);
}

static void program_refuse(CPUI386 *cpu, DosProgram *c)
{
    c->wait = PROGRAM_WAIT;
    c->tried = (u32)cpu->cycle | 1;
}

static void program_want(DosProgram *c, u32 lo, u32 n)
{
    for (int i = 0; i < PROGRAM_WANTS; i++) if (c->want[i].lo == lo && c->want[i].n == n) return;
    c->want[c->wants % PROGRAM_WANTS].lo = lo;
    c->want[c->wants++ % PROGRAM_WANTS].n = n;
}

static u32 program_worth(const DosProgram *c)
{
    const unsigned long long work = c->ran + c->lately, good = c->native + PROGRAM_TRUST;
    return c->slot ? (u32)work : (u32)(work * good / (good + c->missed));
}

static void program_sample(CPUI386 *cpu, u32 at, u32 steps)
{
    const u32 left = steps > program_native ? steps - program_native : 0;
    bart.live.native += steps > program_native ? program_native : steps;
    bart.live.interpreted += left;
    program_native = 0;
    for (DosProgram *c = left ? programs : NULL; c; c = c->next)
        for (u32 i = 0; i < PROGRAM_WANTS; i++) {
            if (at - c->want[i].lo >= c->want[i].n) continue;
            if (c->slot) c->missed += left;
            else c->ran += left;
            break;
        }
    if ((u32)cpu->cycle - program_tick < PROGRAM_LATELY) return;
    program_tick = (u32)cpu->cycle;
    for (DosProgram *c = programs; c; c = c->next) {
        c->lately = (c->lately + c->ran) / 2;
        c->ran = 0;
        if (c->native < PROGRAM_MEMORY && c->missed < PROGRAM_MEMORY) continue;
        c->native /= 2;
        c->missed /= 2;
    }
}

static bool program_system(u32 kind) { return kind != BARTFILE_PARAGRAPH; }

#ifndef BUILD_ESP32
static void program_summary(void);
#endif

static bool program_fits(const BartfileProgram *p)
{
    static const char built[BARTFILE_FIRMWARE_SIZE] = BART_FIRMWARE;
    static const u32 most[] = { [BARTFILE_PARAGRAPH] = 0xa0000, [BARTFILE_SELECTOR] = 0xffff0, [BARTFILE_FLAT] = 0xffff0 };
    return !memcmp(p->head.firmware, built, sizeof built) && p->nentry && p->low < p->high && p->high <= most[p->dos.kind];
}

static bool program_learns = true;
static struct { u32 lo, bytes, marks; uintptr_t at; } program_open_ram;

enum { PROGRAM_MAP_PAGES = 1 << (BARTFILE_LINEAR_BITS - 12), PROGRAM_MAP_TABLES = PROGRAM_MAP_PAGES / 1024, PROGRAM_MAP_USED = 0x60, PROGRAM_MAP_REST = 1 << 20, PROGRAM_MAP_MOST = 1 << 24 };
static struct {
    u32 gen, top, cr3, moves, tried, rest, pages, table[PROGRAM_MAP_TABLES + 1];
    bool ready, changed, split;
} program_map;

static bool program_map_table(u32 page)
{
    for (u32 i = 0; page && i <= PROGRAM_MAP_TABLES; i++) if (program_map.table[i] == page) return true;
    return false;
}

static bool program_page_used(u32 page)
{
    if (program_map_table(page)) return true;
    for (const ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
        for (const u32 *f = s->frame; f && f < s->frame + s->place[s->file.head.nsegment - 1].frame + s->place[s->file.head.nsegment - 1].size / 4096 + 2; f++) if (*f == page) return true;
    return false;
}

static noinline void program_unwatch(u32 page)
{
    if (!page || program_page_used(page)) return;
    bart_code_page[page] = BART_PAGE_UNWATCHED;
    program_map.split = true;
}

static noinline void program_map_change(void)
{
    for (u32 i = 0; i <= PROGRAM_MAP_TABLES; i++) {
        const u32 page = program_map.table[i];
        program_map.table[i] = 0;
        program_unwatch(page);
    }
    program_map.changed = true;
}

static noinline void program_map_written(u32 from, u32 to)
{
    const u32 first = from % 4096 / 4, last = (to - 1) % 4096 / 4, lo = (program_open_ram.lo >> 12) % PROGRAM_MAP_PAGES, n = (program_open_ram.bytes + 3) >> 12;
    bool changed = program_map.table[PROGRAM_MAP_TABLES] == from >> 12 && last >= program_map.top * PROGRAM_MAP_TABLES && first < (program_map.top + 1) * PROGRAM_MAP_TABLES;
    for (u32 i = 0; i < PROGRAM_MAP_TABLES; i++) changed |= program_map.table[i] == from >> 12 && i * 1024 + last >= lo && i * 1024 + first < lo + n;
    if (changed) program_map_change();
    else program_map.split = true;
}

static void program_watch(CPUI386 *cpu, u32 page)
{
    if (bart_code_page[page] != BART_PAGE_UNWATCHED) return;
    const u32 at = page - (u32)((program_open_ram.at + program_open_ram.lo - (uintptr_t)cpu->phys_mem) >> 12), n = (program_open_ram.bytes + 3) >> 12;
    if (at < n) {
        const u32 after = n - at - 1, keep = at > after ? at : after;
        if (keep == after) program_open_ram.lo += (at + 1) << 12;
        program_open_ram.bytes = keep ? (keep << 12) - 3 : 0;
        program_map.split = true;
    }
    bart_code_page[page] = BART_PAGE_CLEAN;
    bart_code_marks++;
    bart_code_watch = true;
    ftlb_flush(cpu);
}

static void program_unmark(const ProgramSlot *own, ProgramPlace *place)
{
    const u32 pages = place->size / 4096 + 2;
    u32 *frame = own->frame + place->frame;
    for (u32 i = 0; i < pages; i++) {
        const u32 page = frame[i];
        frame[i] = 0;
        program_unwatch(page);
    }
}

_Static_assert(BARTFILE_SLOTS_LINKED == PROGRAM_SLOTS && BARTFILE_LINK_WORDS == 8 && BARTFILE_REACH_WORDS == 8, "x_across finds a record by its number");
static struct { u32 row[2 * PROGRAM_ROWS], link[PROGRAM_SLOTS][BARTFILE_LINK_WORDS]; } program_rows;
static u32 program_rows_turn = 1, program_rows_apart = PROGRAM_APARTS;

static void program_rows_drop(void) { bartfile_forget(program_rows.row, PROGRAM_ROWS); }

static struct { const ProgramSlot *slot; unsigned changes; u32 segment, cr0, flags; } program_kept;

static void program_span_drop(const ProgramSlot *slot, u32 segment)
{
    program_kept.slot = NULL;
    u32 n = 0;
    for (u32 i = 0; i < program_spans; i++)
        if (program_span[i].slot != slot || (segment && program_span[i].segment != segment)) program_span[n++] = program_span[i];
    program_spans = n;
}

static void program_unplace(ProgramSlot *s, u32 segment)
{
    ProgramPlace *const place = &s->place[segment - 1];
    place->placed = false;
    memset(s->accepted + place->function, 0, place->functions);
    program_rows_drop();
    program_span_drop(s, segment);
}

static void program_release(ProgramSlot *s)
{
    if (!s->owner) return;
    if (s == program_loading) {
        bartfile_wait();
        program_loading = NULL;
    }
    bart_event("BART unload %s\n", s->owner->path);
    bart.live.unloads += s->owner->slot == s;
    for (ProgramSlot *t = program_slot; t < program_slot + PROGRAM_SLOTS; t++) if (t != s && t->first_slot == s) program_release(t);
    for (u32 i = 0; s->place && i < s->file.head.nsegment; i++) program_unmark(s, &s->place[i]);
    program_ask_places(s);
    program_span_drop(s, 0);
    for (int i = 0; i < PROGRAM_SELECTORS; i++) if (program_selector[i].slot == s) program_selector[i] = (ProgramSelector){ 0 };
    program_room_known = false;
    if (!s->first_slot) {
        if (program_active == s->owner) program_active = NULL;
        s->owner->slot = NULL;
        bartfile_close(&s->file);
    }
    if (program_patched == s) program_patched = NULL;
    program_places++;
    memset(s, 0, sizeof *s);
    program_ask_waiting();
}

static void program_owners_find(ProgramSlot *s, u32 pages)
{
    s->owner_of = bart_calloc(pages, sizeof *s->owner_of);
    for (const ProgramPlace *place = s->place; s->owner_of && place && place < s->place + s->file.head.nsegment; place++)
        for (u32 f = place->function; f < place->function + place->functions; f++) {
            u32 at, bytes;
            for (BartfileRanges r = bartfile_dos_ranges(&s->file, f); bartfile_dos_range(&r, &at, &bytes);)
                for (u32 i = (at - place->start) >> 12; bytes && i <= (at - place->start + bytes - 1) >> 12; i++) {
                    if (!s->owner_of[place->frame + i].to) s->owner_of[place->frame + i].from = (u16)f;
                    s->owner_of[place->frame + i].to = (u16)(f + 1);
                }
        }
}

static bool program_shares(const ProgramSlot *s) { return s->file.dos.kind >= BARTFILE_FLAT && s->file.head.nsegment <= BARTFILE_REACHES; }

static u32 program_proofs(const ProgramSlot *s)
{
    const u32 functions = s->file.head.nfunction;
    u32 n = 2 * PROGRAM_PROOF_WAYS;
    while (n < PROGRAM_PROOFS ? n < functions : 2 * PROGRAM_PROOF_SHARE * n <= functions) n *= 2;
    return n;
}

static void program_tables(ProgramSlot *s)
{
    const u32 n = s->file.head.nfunction, copies = program_system(s->file.dos.kind) ? 1 : PROGRAM_COPIES;
    s->accepted = bart_calloc(n, copies);
    s->proof = bart_calloc(program_proofs(s) * copies, sizeof *s->proof);
    s->patch = bart_calloc(PROGRAM_PATCHES * copies, sizeof *s->patch);
    if (s->file.dos.kind != BARTFILE_SELECTOR) s->patched = bart_calloc(2 * BARTFILE_PATCHES * copies, 4);
    if (!program_system(s->file.dos.kind)) {
        const u32 each = (s->file.high - s->file.low) / 4096 + 2;
        s->place = bart_calloc(copies, sizeof *s->place);
        s->frame = bart_calloc(each * copies, sizeof *s->frame);
        if (s->place) *s->place = (ProgramPlace){ .start = s->file.low, .size = s->file.high - s->file.low, .functions = n };
        program_owners_find(s, each);
        return;
    }
    u32 pages = 0, start = 0;
    s->place = bart_calloc(s->file.head.nsegment, sizeof *s->place);
    for (u32 i = 0; s->place && i < s->file.head.nsegment; i++) {
        const u8 *row = s->file.row + i * sizeof(BartfileRow);
        ProgramPlace *place = &s->place[i];
        *place = (ProgramPlace){ .start = start, .size = cle_u32(row), .frame = pages, .function = cle_u32(row + 4) };
        place->functions = (i + 1 < s->file.head.nsegment ? cle_u32(row + 12) : n) - place->function;
        start += place->size;
        pages += place->size / 4096 + 2;
    }
    s->frame = bart_calloc(pages, sizeof *s->frame);
    if (program_shares(s)) s->reach = bart_calloc(s->file.head.nsegment, 4 * BARTFILE_REACH_WORDS);
    program_owners_find(s, pages);
}

static u32 program_owners(const ProgramPlace *place, u32 from, u32 to, u32 *end)
{
    u32 first = ~0u;
    *end = 0;
    for (u32 i = (from - place->start) >> 12; i <= (to - 1 - place->start) >> 12; i++) {
        const u32 low = program->owner_of[place->frame + i].from, high = program->owner_of[place->frame + i].to;
        if (high && low < first) first = low;
        if (high > *end) *end = high;
    }
    return first;
}

static int program_by_sum(const void *left, const void *right)
{
    const ProgramSign *a = left, *b = right;
    if (a->bytes != b->bytes) return a->bytes < b->bytes ? -1 : 1;
    return a->crc < b->crc ? -1 : a->crc > b->crc;
}

static bool program_moves(const BartfileProgram *p, u32 from, u32 bytes)
{
    const u32 width = p->dos.kind >= BARTFILE_FLAT ? 4 : 2;
    BartfileReader fixups;
    if (!p->nfixup) return false;
    for (u32 at = bartfile_dos_fixup(p, from < width ? 0 : from - width + 1, &fixups); bartfile_dos_fixups(&fixups, &at) && at < from + bytes;)
        if (at + width > from) return true;
    return false;
}

static u32 program_zeros(u32 bytes)
{
    static const u8 zero[64];
    u32 crc = 0;
    for (u32 n; bytes; bytes -= n) {
        n = bytes < sizeof zero ? bytes : sizeof zero;
        crc = cle_crc32(crc, zero, n);
    }
    return crc;
}

static DosProgram *program_remember_system(const char *path, const BartfileProgram *p)
{
    const bool flat = p->dos.kind >= BARTFILE_FLAT;
    const u32 most = p->head.nsegment * PROGRAM_MARKS, room = !flat ? p->head.nsegment : p->head.nfunction < most ? p->head.nfunction : most;
    DosProgram *c = bart_resize(NULL, sizeof *c + room * sizeof *c->sign);
    if (!c) return NULL;
    *c = (DosProgram){ .head = p->head, .kind = p->dos.kind, .base = p->dos.base, .size = p->high, .nblock = p->nentry, .nfunction = p->head.nfunction };
    snprintf(c->path, sizeof c->path, "%s", path);
    for (u32 i = 0, start = 0; i < p->head.nsegment; i++) {
        const BartfileRow *row = (const BartfileRow *)p->row + i;
        const u32 size = cle_u32((const u8 *)&row->size), f0 = cle_u32((const u8 *)&row->function), f1 = i + 1 < p->head.nsegment ? cle_u32((const u8 *)&row[1].function) : p->head.nfunction;
        const u32 apart = (f1 - f0) / PROGRAM_MARKS + 1, before = c->nsign;
        for (u32 f = f0; f < f1; f++) {
            u32 from, bytes, more, n;
            BartfileRanges r = bartfile_dos_ranges(p, f);
            if ((flat && (f - f0) % apart && apart > 4) || !bartfile_dos_range(&r, &from, &bytes) || bytes > 0xffff || bartfile_dos_range(&r, &more, &n) || (flat && program_moves(p, from, bytes))) continue;
            const ProgramSign now = { from - start, bartfile_dos_crc(p, f), size, (u16)(i + p->dos.base), (u16)bytes };
            if (flat && bytes >= PROGRAM_MARK_LEAST && bytes <= PROGRAM_MARK_MOST && c->nsign < before + PROGRAM_MARKS && now.crc != program_zeros(bytes)) c->sign[c->nsign++] = now;
            else if (!flat && bytes >= 8 && (c->nsign == before || bytes > c->sign[before].bytes)) {
                c->sign[before] = now;
                c->nsign = before + 1;
            }
        }
        start += size;
    }
    if (!flat || !c->nsign) return c;
    qsort(c->sign, c->nsign, sizeof *c->sign, program_by_sum);
    u32 n = 0;
    for (u32 i = 0; i < c->nsign; i++) {
        const bool twin = (i && !program_by_sum(&c->sign[i], &c->sign[i - 1])) || (i + 1 < c->nsign && !program_by_sum(&c->sign[i], &c->sign[i + 1]));
        if (!twin) c->sign[n++] = c->sign[i];
    }
    c->nsign = n;
    DosProgram *less = bart_resize(c, sizeof *c + n * sizeof *c->sign);
    return less ? less : c;
}

static DosProgram *program_remember(const char *path, const BartfileProgram *p)
{
    if (program_system(p->dos.kind)) return program_remember_system(path, p);
    DosProgram *c = bart_resize(NULL, sizeof *c + PROGRAM_SIGNS * sizeof *c->sign);
    if (!c) return NULL;
    *c = (DosProgram){ .head = p->head, .kind = p->dos.kind, .base = p->dos.base, .size = p->high, .nblock = p->nentry, .nfunction = p->head.nfunction };
    snprintf(c->path, sizeof c->path, "%s", path);
    BartfileWalk w = bartfile_dos_walk(p);
    u32 segments = 0, last = 0xffffffff, before = 0xffffffff;
    for (BartfileBlock b; bartfile_dos_next(p, &w, &b); last = bartfile_dos_segment(p, b.key)) segments += last != bartfile_dos_segment(p, b.key);
    const u32 most = segments < PROGRAM_SIGNS ? PROGRAM_SIGNS / segments : 1;
    for (u32 least = PROGRAM_KNOWN; !c->nsign && least >= PROGRAM_LEAST; least /= 4) {
        u32 here = 0;
        last = before = 0xffffffff;
        w = bartfile_dos_walk(p);
        for (BartfileBlock b; bartfile_dos_next(p, &w, &b) && c->nsign < PROGRAM_SIGNS;) {
            if (b.function == before) continue;
            before = b.function;
            if (last != bartfile_dos_segment(p, b.key)) here = 0;
            last = bartfile_dos_segment(p, b.key);
            u32 from, bytes, more, n;
            BartfileRanges r = bartfile_dos_ranges(p, b.function);
            if (here == most || !bartfile_dos_range(&r, &from, &bytes) || bytes < least || bytes > 0xffff || bartfile_dos_range(&r, &more, &n)) continue;
            if (program_moves(p, from, bytes) || bartfile_dos_crc(p, b.function) == program_zeros(bytes)) continue;
            c->sign[c->nsign++] = (ProgramSign){ from, bartfile_dos_crc(p, b.function), 0, (u16)last, (u16)bytes };
            here++;
        }
    }
    return c;
}

static u32 program_edge(void) { return program_arena > ARENA_PAGES ? 0 : ARENA_EDGE; }

static u32 program_limit(void)
{
    const u32 most = PROGRAM_WINDOW - program_edge(), arena_bytes = program_arena * ARENA_PAGE;
    return arena_bytes < most ? arena_bytes : most;
}

static void program_scan(void)
{
#ifndef BUILD_ESP32
    if (!arena && getenv("BART_ARENA")) program_arena = (u32)atoi(getenv("BART_ARENA"));
#endif
    for (ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) program_release(s);
    bart.live.refused = 0;
    program_paragraphs = program_segments = false;
    program_flats = NULL;
    while (programs) {
        DosProgram *next = programs->next;
        bart_free(programs);
        programs = next;
    }
    for (BartSite *site = bart.live.site; site < bart.live.site + BART_SITES; site++) site->owner = BART_NO_OWNER;
    u32 found = 0;
    DIR *dir = opendir(BART_DIR);
    for (struct dirent *e; dir && (e = readdir(dir));) {
        const size_t n = strlen(e->d_name);
        char path[96];
        ProgramSlot s = { .file = { .room = ARENA_FROM, .rooms = program_limit() - ARENA_FROM } };
        if (n < 6 || strcasecmp(e->d_name + n - 5, ".bart") || n + sizeof BART_DIR >= sizeof path) continue;
        snprintf(path, sizeof path, BART_DIR "/%s", e->d_name);
        const int64_t start = bart_us();
        DosProgram *c = bartfile_open(path, &s.file) && program_fits(&s.file) ? program_remember(path, &s.file) : NULL;
        bart.live.load_us += (u32)(bart_us() - start);
        bart.live.read_bytes += s.file.head.size;
        bart.live.refused += !c;
        if (c) {
            c->index = found < BART_NO_OWNER ? found : BART_NO_OWNER;
            found++;
            program_tables(&s);
            c->code = s.file.banks;
            c->stride = s.file.stride;
            c->room = arena_round(bart_calloc_used() + s.file.head.size - s.file.head.bank + 16);
            c->next = programs;
            programs = c;
            program_paragraphs |= c->kind == BARTFILE_PARAGRAPH;
            program_segments |= c->kind == BARTFILE_SELECTOR;
            if (c->kind >= BARTFILE_FLAT) {
                c->flat = program_flats;
                program_flats = c;
            }
            bart_event("BART found %s blocks=%u functions=%u bytes=%u code=%u\n", c->path, (unsigned)c->nblock, (unsigned)c->nfunction, (unsigned)(c->room + c->code), (unsigned)c->code);
        }
        bartfile_close(&s.file);
    }
    if (dir) closedir(dir);
    program_ask_again();
#ifndef BUILD_ESP32
    static int once;
    if (!once++) atexit(program_summary);
    ne_check = getenv("BART_CHECK") != NULL;
#endif
}

static bool program_mode(CPUI386 *cpu, u32 kind)
{
    if (kind == BARTFILE_PARAGRAPH) return aot_mode_allows_native(cpu);
    if (kind >= BARTFILE_FLAT) return cpu->sp_mask == 0xffffffff && (le_flat_kernel(cpu) || le_flat_user(cpu));
    return cpu->code16 && cpu->cpl == 3 && cpu->sp_mask == 0xffff && (cpu->cr0 & CR0_PG) && (cpu->cr0 & 1) && !(cpu->flags & (VM | TF | 0x10000));
}

static bool program_flat(void) { return program->file.dos.kind >= BARTFILE_FLAT; }

static u32 program_moved(void) { return program->file.dos.base + program->rs; }

static u32 program_ip(u32 ip) { return program_flat() ? ip + program->rs : ip; }

static u32 program_key(u32 sel, u32 ip)
{
    if (program_flat()) return program->segment << 20 | ((ip - program->rs) & 0xfffff);
    return (program->file.dos.kind == BARTFILE_SELECTOR ? program->segment : sel - program->rs) << 16 | (ip & 0xffff);
}

static bool program_covers(u32 function, u32 from, u32 to)
{
    u32 at, bytes;
    for (BartfileRanges r = bartfile_dos_ranges(&program->file, function); bartfile_dos_range(&r, &at, &bytes);)
        if (from < at + bytes && to > at) return true;
    return false;
}

static ProgramProof *program_proof_set(const ProgramSlot *s, u32 function)
{
    return &s->proof[(function & (program_proofs(s) / PROGRAM_PROOF_WAYS - 1)) * PROGRAM_PROOF_WAYS];
}

static ProgramProof *program_proof(const ProgramSlot *s, u32 function)
{
    ProgramProof *const set = program_proof_set(s, function);
    for (int i = 0; i < PROGRAM_PROOF_WAYS; i++) if (set[i].function == function && (set[i].first || set[i].tries)) return &set[i];
    return NULL;
}

static ProgramProof program_bounds(const ProgramSlot *s, u32 function);

static void program_lost(ProgramSlot *s, u32 function)
{
    if (program_system(s->file.dos.kind)) return;
    const ProgramProof p = program_bounds(s, function);
    u32 i = s->losts++;
    for (; i && s->lost[i - 1].from > p.first - 1; i--) s->lost[i] = s->lost[i - 1];
    s->lost[i].from = p.first - 1;
    s->lost[i].to = p.last;
    for (;;) {
        u32 near = 0, least = ~0u;
        for (i = 1; i < s->losts; i++) {
            const u32 end = s->lost[i - 1].to + 1u, gap = s->lost[i].from > end ? s->lost[i].from - end : 0;
            if (gap < least) least = gap, near = i;
        }
        if (least && s->losts <= PROGRAM_LOST) return;
        if (s->lost[near].to > s->lost[near - 1].to) s->lost[near - 1].to = s->lost[near].to;
        s->losts--;
        memmove(&s->lost[near], &s->lost[near + 1], (s->losts - near) * sizeof *s->lost);
    }
}

static ProgramProof *program_proof_new(ProgramSlot *s, u32 function)
{
    ProgramProof *const set = program_proof_set(s, function), *to = program_proof(s, function);
    if (to) return to;
    for (int i = 0; !to && i < PROGRAM_PROOF_WAYS; i++) if (!set[i].first && !set[i].tries) to = &set[i];
    for (int i = 0; !to && i < PROGRAM_PROOF_WAYS; i++) if (!s->accepted[set[i].function]) to = &set[i];
    if (!to) {
        to = &set[s->dropped++ % PROGRAM_PROOF_WAYS];
        program_lost(s, to->function);
    }
    *to = (ProgramProof){ .function = (u16)function };
    return to;
}

static void program_proofs_forget(ProgramSlot *s, u32 function, u32 functions, bool ranges)
{
    for (ProgramProof *p = s->proof; p < s->proof + program_proofs(s); p++) {
        if (p->function - function >= functions) continue;
        p->tries = 0;
        if (ranges) p->first = 0;
    }
}

static ProgramProof program_bounds(const ProgramSlot *s, u32 function)
{
    const ProgramProof *const p = program_proof(s, function);
    if ((p && p->first) || !s->accepted[function]) return p ? *p : (ProgramProof){ 0 };
    u32 at, bytes, low = 0xffffffff, high = 0;
    for (BartfileRanges r = bartfile_dos_ranges(&s->file, function); bartfile_dos_range(&r, &at, &bytes);) {
        if (at < low) low = at;
        if (at + bytes > high) high = at + bytes;
    }
    return high ? (ProgramProof){ .first = (u16)(1 + (low >> 4)), .last = (u16)((high - 1) >> 4) } : (ProgramProof){ .first = 1 };
}

static bool program_touched(u32 function, u32 from, u32 to)
{
    if (!program_system(program->file.dos.kind) && !program_proof(program, function)) {
        u32 i = 0;
        while (i < program->losts && ((to - 1) >> 4 < program->lost[i].from || from >> 4 > program->lost[i].to)) i++;
        if (i == program->losts) return false;
    }
    const ProgramProof p = program_bounds(program, function);
    return p.first && ((to - 1) >> 4) + 1 >= p.first && from >> 4 <= p.last;
}

static const u8 *program_real_page(CPUI386 *cpu, u32 lin, u32 n)
{
    u32 page = lin & ~4095u, entry;
    if (!n || n > 4096 - (lin & 4095)) return NULL;
    if (cpu->cr0 & CR0_PG) {
        const u32 root = cpu->cr3 & ~4095u;
        if (!bart_ne_ram(cpu, root)) return NULL;
        memcpy(&entry, cpu->phys_mem + cpui386_host(root) + (page >> 22) * 4, 4);
        if ((entry & 0x85) != 5 || !bart_ne_ram(cpu, entry & ~4095u)) return NULL;
        memcpy(&entry, cpu->phys_mem + cpui386_host(entry & ~4095u) + (page >> 12 & 1023) * 4, 4);
        if ((entry & 5) != 5) return NULL;
        page = entry & ~4095u;
    }
    return page <= (u32)cpu->phys_mem_size - 4096 && direct_page(cpu, page) ? cpu->phys_mem + cpui386_host(page) + (lin & 4095) : NULL;
}

static bool program_real(const CPUI386 *cpu) { return !(cpu->cr0 & 1) || (cpu->flags & VM); }

static const u8 *program_page(CPUI386 *cpu, u32 lin, u32 n) { return program_real(cpu) ? program_real_page(cpu, lin, n) : cpu->cpl ? bart_ne_page(cpu, lin, n) : le_page(cpu, lin, n); }

static const u8 *program_bytes(CPUI386 *cpu, u32 place)
{
    return program_page(cpu, program->origin + place, 1);
}

static void program_proven(CPUI386 *cpu, u32 function, bool same)
{
    for (ProgramPatch *p = program->patch; p < program->patch + PROGRAM_PATCHES; p++) {
        if (!p->bytes) continue;
        int i = 0;
        while (i < p->n && p->function[i] != function) i++;
        if (i == p->n && program_touched(function, p->from, p->from + p->bytes)) p->bytes = 0;
        else if (i < p->n) {
            const u8 *now = same ? program_bytes(cpu, p->from) : NULL;
            if (now) memcpy(p->was, now, p->bytes);
            p->good = now != NULL;
        }
    }
}

static bool program_fetched(CPUI386 *cpu, u32 page)
{
    if (ftlb[page & (FTLB_N - 1)].rtag == page) return true;
    if (!program_page(cpu, page << 12, 1)) return false;
    if (!(cpu->cr0 & CR0_PG)) return true;
    const u8 *root = cpu->phys_mem + cpui386_host(cpu->cr3 & ~4095u) + (page >> 10) * 4;
    u32 pde, pte;
    memcpy(&pde, root, 4);
    memcpy(&pte, cpu->phys_mem + cpui386_host(pde & ~4095u) + (page & 1023) * 4, 4);
    return pde & pte & 0x20;
}

static u32 *program_frame(u32 page)
{
    const ProgramPlace *place = &program->place[program->segment - 1];
    return &program->frame[place->frame + page - ((place->origin + place->start) >> 12)];
}

static void program_unpatch(u32 from, u32 to)
{
    for (const ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) {
        if (!s->patched) continue;
        u32 *const tag = s == program_patched ? program_tag : s->patched;
        for (u32 i = 0; i < BARTFILE_PATCHES; i++) {
            const u32 at = s->file.dos.kind == BARTFILE_PARAGRAPH ? tag[i] << 2 >> 2 : s->patched[BARTFILE_PATCHES + i] << 12 | (tag[i] & 4095);
            if (at < to && at + 4 > from) tag[i] = ~0u;
        }
    }
}

typedef struct { u32 from, to, places, stores; bool covered; } ProgramGap;
static ProgramGap program_gap[PROGRAM_GAPS], program_around;

static void program_gap_drop(u32 from, u32 to)
{
    for (ProgramGap *g = program_gap; g < program_gap + PROGRAM_GAPS; g++) if (from < g->to && to > g->from) g->places = 0;
}

static bool program_mark(CPUI386 *cpu, u32 lin, const u8 *p)
{
    const u32 page = (u32)(p - cpu->phys_mem) >> 12;
    if (!program_fetched(cpu, lin >> 12) || page >= BART_CODE_PAGES) return false;
    u32 *const frame = program_frame(lin >> 12);
    if (*frame != page) {
        program_unpatch(page << 12, (page + 1) << 12);
        program_gap_drop(*frame << 12, (*frame + 1) << 12);
        program_gap_drop(page << 12, (page + 1) << 12);
        program_frames++;
        if (page < 0xa0 && program_system(program->file.dos.kind)) program_room_known = false;
        if (cpu->cpl != 3) program->place[program->segment - 1].user = false;
    }
    *frame = page;
    program_watch(cpu, page);
    return true;
}

static const u8 *program_code(CPUI386 *cpu, u32 lin, u32 n)
{
    const u8 *p = program_page(cpu, lin, n);
    return p && program_mark(cpu, lin, p) ? p : NULL;
}

typedef const u8 *ProgramBytes(CPUI386 *cpu, u32 lin, u32 n);

static bool program_sum_at(CPUI386 *cpu, const BartfileProgram *file, u32 lin, const u32 *object, u32 from, u32 bytes, u32 *crc, ProgramBytes *read)
{
    for (u32 n; bytes; from += n, bytes -= n) {
        n = 4096 - ((lin + from) & 4095);
        if (n > bytes) n = bytes;
        const u8 *p = read(cpu, lin + from, n);
        const u32 cut = n < bytes && file->dos.kind >= BARTFILE_FLAT ? bartfile_dos_split(file, from + n) : 0;
        u8 both[4];
        if (!p) return false;
        if (cut && cut == n) {
            const u8 *more = read(cpu, lin + from + n, 4 - n);
            if (!more) return false;
            memcpy(both, p, n);
            memcpy(both + n, more, 4 - n);
            p = both;
            n = 4;
        } else n -= cut;
        *crc = bartfile_dos_sum(file, *crc, from, n, p - from, object);
    }
    return true;
}

static bool program_sum(CPUI386 *cpu, u32 from, u32 bytes, u32 *crc)
{
    const u32 lin = program->origin;
    if (!program_system(program->file.dos.kind)) {
        const u8 *p = program_page(cpu, lin + from, 1);
        for (u32 at = lin + from; p && at < lin + from + bytes; at = (at | 4095) + 1) {
            if (program_code(cpu, at, 1) != p + (at - lin - from)) return false;
        }
        if (p) *crc = bartfile_dos_sum(&program->file, *crc, from, bytes, p - from, (u32[]){ program_moved() });
        return p;
    }
    return program_sum_at(cpu, &program->file, lin, program->place[program->segment - 1].object, from, bytes, crc, program_code);
}

static bool program_objects(CPUI386 *cpu, const ProgramSlot *s, u32 segment, u32 origin, u32 *object)
{
    for (u32 k = 0; k < BARTFILE_OBJECTS; k++) {
        u32 at, value, now = 0;
        object[k] = 0;
        if (!bartfile_dos_anchor(&s->file, segment - 1, k, &at, &value)) continue;
        for (u32 i = 0; i < 4; i++) {
            const u8 *p = program_page(cpu, origin + at + i, 1);
            if (!p) return false;
            now |= (u32)*p << 8 * i;
        }
        object[k] = now - value;
    }
    return true;
}

static bool program_moved_again(CPUI386 *cpu)
{
    ProgramPlace *place = &program->place[program->segment - 1];
    u32 object[BARTFILE_OBJECTS];
    if (!program_flat() || !program_objects(cpu, program, program->segment, program->origin, object) || !memcmp(object, place->object, sizeof object)) return false;
    memcpy(place->object, object, sizeof object);
    program_rows_drop();
    memset(program->accepted + place->function, 0, place->functions);
    program_proofs_forget(program, place->function, place->functions, false);
    return true;
}

static bool program_hit;

static bool program_same(CPUI386 *cpu, u32 function)
{
    u32 from, bytes, crc = 0, low = 0xffffffff, high = 0;
    bool same = true;
    PROF_IN();
    bart_checks++;
    for (BartfileRanges r = bartfile_dos_ranges(&program->file, function); bartfile_dos_range(&r, &from, &bytes);) {
        if (from < low) low = from;
        if (from + bytes > high) high = from + bytes;
        same = same && program_sum(cpu, from, bytes, &crc);
        if (!same) return false;
    }
    ProgramProof *const proof = program_proof_new(program, function);
    if (high) {
        for (u32 page = (program->origin + low) >> 12; !proof->first && page <= (program->origin + high - 1) >> 12; page++) {
            const u32 frame = *program_frame(page) << 12, from = program->origin + low, to = program->origin + high;
            const u32 a = frame | (from >> 12 == page ? from & 4095 : 0), b = frame + (to >> 12 == page ? to & 4095 : 4096);
            for (ProgramGap *g = program_gap; g < program_gap + PROGRAM_GAPS; g++) if (!g->covered && a < g->to && b > g->from) g->places = 0;
            program_unpatch(a, b);
        }
        proof->first = (u16)(1 + (low >> 4));
        proof->last = (u16)((high - 1) >> 4);
        const u32 end = program->origin + high;
        if (!program_system(program->file.dos.kind) && end <= 0xa0000) program_room_known = false;
        for (u32 at = low >> 12; at <= (high - 1) >> 12; at++) program->pages[at >> 5] |= 1u << (at & 31);
    } else proof->first = 1;
    PROF_OUT(7);
    same = same && high <= program->place[program->segment - 1].limit && crc == bartfile_dos_crc(&program->file, function);
    if (!same && program_moved_again(cpu)) return program_same(cpu, function);
    program_proven(cpu, function, same);
    program->proven += same;
    return program->accepted[function] = same;
}

static bool program_holds(const ProgramSlot *s) { return s->owner && !s->first_slot; }

static u32 program_least(void)
{
    u32 least = PROGRAM_SLOTS;
    for (u32 i = 0; i < PROGRAM_SLOTS; i++)
        if (program_holds(&program_slot[i]) && (least == PROGRAM_SLOTS || program_worth(program_slot[i].owner) < program_worth(program_slot[least].owner))) least = i;
    return least;
}

static bool program_choose(const DosProgram *c, u32 *room, u32 *gone)
{
    const u32 size = c->room + c->code, end = program_limit();
    unsigned long long least = ~0ull;
    bool free = false;
    for (const ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) free |= !s->owner;
    for (const ProgramSlot *after = NULL; after < program_slot + PROGRAM_SLOTS; after = after ? after + 1 : program_slot) {
        if (after && !program_holds(after)) continue;
        const u32 from = after ? after->file.room + after->file.rooms + after->file.banks : ARENA_FROM;
        unsigned long long sum = 0;
        u32 out = 0;
        if (from > end || size > end - from) continue;
        for (u32 i = 0; i < PROGRAM_SLOTS; i++) {
            const BartfileProgram *p = &program_slot[i].file;
            if (program_holds(&program_slot[i]) && p->room < from + size && p->room + p->rooms + p->banks > from) out |= 1u << i;
        }
        if (!free && !out && program_least() < PROGRAM_SLOTS) out = 1u << program_least();
        if (!free && !out) continue;
        for (u32 i = 0; i < PROGRAM_SLOTS; i++) if (out >> i & 1) sum += 1ull + program_worth(program_slot[i].owner);
        if (sum >= least) continue;
        least = sum;
        *room = from;
        *gone = out;
    }
    return least != ~0ull && (!*gone || program_worth(c) > least + least / 4 + c->price);
}

static bool program_yield(CPUI386 *cpu)
{
    ProgramSlot *old = NULL;
    for (ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
        if (s->owner && !s->first_slot && s != program && s != program_loading && (u32)cpu->cycle - s->used >= PROGRAM_IDLE && (!old || (u32)cpu->cycle - s->used > (u32)cpu->cycle - old->used)) old = s;
    if (old) program_release(old);
    return old;
}

static int64_t program_began;

static void program_open(CPUI386 *cpu, DosProgram *c)
{
    ProgramSlot *s;
    u32 room, gone;
    if (program_loading || !program_choose(c, &room, &gone)) return;
    for (u32 i = 0; i < PROGRAM_SLOTS; i++) {
        if (gone >> i & 1) program_release(&program_slot[i]);
    }
    for (s = program_slot; s->owner; s++);
    program = program_slot;
    s->owner = c;
    s->file = (BartfileProgram){ .room = room, .rooms = c->room, .banks = c->code, .stride = c->stride };
    program_loading = s;
    program_began = bart_us();
    aot_cpu = cpu;
    bartfile_begin(c->path, &s->file);
}

static void program_drop(DosProgram *c)
{
    DosProgram **p = &programs;
    while (*p != c) p = &(*p)->next;
    *p = c->next;
    for (p = &program_flats; *p && *p != c;) p = &(*p)->flat;
    if (*p) *p = c->flat;
    for (ProgramSelector *k = program_selector; k < program_selector + PROGRAM_SELECTORS; k++) if (k->owner == c) *k = (ProgramSelector){ 0 };
    for (ProgramPlain *k = program_plain; k < program_plain + PROGRAM_PLAIN_SETS * PROGRAM_PLAIN_WAYS; k++) if (k->owner == c) *k = (ProgramPlain){ 0 };
    bart_free(c);
}

static void program_arrive(CPUI386 *cpu)
{
    static const void *const abi[] = {
#include "abi.h"
    };
    ProgramSlot *const s = program = program_loading;
    DosProgram *const c = s->owner;
    program_loading = NULL;
    s->used = (u32)cpu->cycle;
    const bool read = bartfile_take(&s->file), same = read && !memcmp(&s->file.head, &c->head, sizeof c->head);
    if (same) program_tables(s);
    if (!s->accepted || !s->proof || !s->patch || !s->place || !s->frame || !s->owner_of || (program_shares(s) && !s->reach) || !bartfile_map(&s->file, program_edge() + s->file.room + s->file.rooms, abi, sizeof abi / sizeof *abi)) {
        if (read) printf("BART refused %s: %s\n", c->path, same ? "it does not fit the arena" : "the file changed after the reset");
        program_release(s);
        program_drop(c);
        bart.live.refused++;
        return;
    }
    bart.live.load_us += (u32)(bart_us() - program_began);
    bart.live.read_bytes += s->file.head.size;
    c->slot = s;
    c->price = c->head.size * PROGRAM_PRICE;
    s->epoch = aot_code_check_epoch;
    program_rows_drop();
    program_ask_waiting();
    for (int i = 0; i < PROGRAM_WANTS; i++) program_ask_range(c->want[i].lo, c->want[i].n);
    bart_event("BART loaded %s at=%x\n", c->path, (unsigned)s->file.at);
}

static void program_clear(void)
{
    program_room_known = false;
    program->losts = program->proven = program->beside = 0;
    memset(program->accepted, 0, program->file.head.nfunction);
    for (ProgramProof *p = program->proof; p < program->proof + program_proofs(program); p++) p->first = 0;
    memset(program->pages, 0, sizeof program->pages);
    memset(program->patch, 0, PROGRAM_PATCHES * sizeof *program->patch);
    program_rows_drop();
}

_Static_assert(FTLB_N == BARTFILE_PAGE_TAGS && sizeof(struct ftlb_entry) == 16 && offsetof(struct ftlb_entry, wtag) == 4 && offsetof(struct ftlb_entry, delta) == 8, "pages");
_Static_assert(BARTFILE_WINDOW_WRITE == offsetof(VgaWindow, size) && BARTFILE_WINDOW_READ == offsetof(VgaWindow, read) && BARTFILE_WINDOW_CELLS == offsetof(VgaWindow, cells) && BARTFILE_WINDOW_MASK == offsetof(VgaWindow, mask) && BARTFILE_WINDOW_PLANE == offsetof(VgaWindow, plane) && BARTFILE_WINDOW_LATCH == offsetof(VgaWindow, latch) && BARTFILE_WINDOW_ONE == offsetof(VgaWindow, one) && BARTFILE_WINDOW_SPOT == offsetof(VgaWindow, spot) && BARTFILE_WINDOW_MASKED == offsetof(VgaWindow, masked) && BARTFILE_WINDOW_BITS == offsetof(VgaWindow, bits) && BARTFILE_WINDOW_SET_MASK == offsetof(VgaWindow, set_mask) && BARTFILE_WINDOW_SET_VALUE == offsetof(VgaWindow, set_value) && BARTFILE_WINDOW_COLORS == offsetof(VgaWindow, colors) && BARTFILE_WINDOW_PLAIN == offsetof(VgaWindow, plain) && BARTFILE_WINDOW_OPEN_BITS == offsetof(VgaWindow, open_bits) && BARTFILE_WINDOW_SINGLE == offsetof(VgaWindow, single) && BARTFILE_WINDOW_INDEX == offsetof(VgaWindow, gr_index) && BARTFILE_WINDOW_GRAPHICS == offsetof(VgaWindow, gr) && BARTFILE_WINDOW_SEQUENCER_INDEX == offsetof(VgaWindow, sr_index) && BARTFILE_WINDOW_SEQUENCER == offsetof(VgaWindow, sr) && BARTFILE_WINDOW_STATUS == offsetof(VgaWindow, status) && BARTFILE_WINDOW_FLIP_FLOP == offsetof(VgaWindow, flip_flop) && BARTFILE_WINDOW_HOLD == offsetof(VgaWindow, hold) && BARTFILE_WINDOW_MARKS == offsetof(VgaWindow, marks) && 4 << BARTFILE_WINDOW_PIECE == 1 << VGA_PIECE_SHIFT, "window");
_Static_assert(BARTFILE_REFUSED == AOT_INTERP, "status");
_Static_assert(offsetof(AotState, ram_end) == BARTFILE_RAM_END && offsetof(AotState, store_from) == BARTFILE_STORE_FROM && offsetof(AotState, ok) == 128 && offsetof(AotState, object) == BARTFILE_OBJECT && sizeof ((AotState *)0)->object == 4 * BARTFILE_OBJECTS && offsetof(AotState, mem) == BARTFILE_MEM, "state shared with translated code");
_Static_assert(BARTFILE_DIRECT == 292 && BARTFILE_PC == 488 && BARTFILE_ACCEPTED == 500 && BARTFILE_ENTRIES == 504 && BARTFILE_SETS == 508 && BARTFILE_PAGES == 512 && BARTFILE_VIDEO == 516 && BARTFILE_OPEN == 520 && BARTFILE_OPEN_BYTES == 524 && BARTFILE_OPEN_AT == 528 && BARTFILE_AWAY == 532 && BARTFILE_PATCHED == 536 && BARTFILE_FILLED == 664 && BARTFILE_KNOWN == 668 && BARTFILE_STORE_TO == 672 && BARTFILE_FROM == 676 && BARTFILE_ONLY == 680 && BARTFILE_AT_SLOT == 684 && BARTFILE_LINKS == 688 && BARTFILE_PORTS == 692 && BARTFILE_STATUS == 696 && BARTFILE_WORDS_MASK == 700, "state words of ABI.md");

static void program_at(ProgramSlot *s, u32 segment)
{
    const ProgramPlace *place = &s->place[segment - 1];
    program = s;
    s->segment = segment;
    s->origin = place->origin;
    s->lo = place->origin + place->start;
    s->n = place->size;
    s->rs = s->file.dos.kind >= BARTFILE_FLAT ? s->lo : 0;
}

static bool program_settle(CPUI386 *cpu, DosProgram *c, u32 segment, u32 base)
{
    if (!c->slot) {
        u32 size = 0;
        for (const ProgramSign *g = c->sign; g < c->sign + c->nsign && !size; g++) if (g->segment == segment) size = g->size;
        program_want(c, base, size);
        program_open(cpu, c);
        program_refuse(cpu, c);
        return false;
    }
    ProgramSlot *s = c->slot;
    ProgramPlace *place = &s->place[segment - 1];
    const bool fresh = !place->placed || place->origin != base - place->start;
    if (fresh) {
        if (c->kind >= BARTFILE_FLAT && !program_objects(cpu, s, segment, base - place->start, place->object)) {
            program_unplace(s, segment);
            return false;
        }
        program_unmark(s, place);
        memset(s->accepted + place->function, 0, place->functions);
        program_proofs_forget(s, place->function, place->functions, true);
        memset(s->patch, 0, PROGRAM_PATCHES * sizeof *s->patch);
        place->origin = base - place->start;
        place->gen = tlb_gen;
        place->placed = true;
        program_rows_drop();
        program_places++;
        if (c->kind >= BARTFILE_FLAT) {
            const bool paging = cpu->cr0 & CR0_PG;
            while (program_spans_paged != paging && program_spans) program_unplace(program_span->slot, program_span->segment);
            program_spans_paged = paging;
            place->placed = true;
            program_places++;
            if (!paging) aot_code_check_epoch++;
            program_span_drop(s, segment);
            for (u32 i = program_spans; i--;)
                if (program_span[i].lo - base < place->size || base - program_span[i].lo < program_span[i].n) program_unplace(program_span[i].slot, program_span[i].segment);
            if (program_spans == PROGRAM_SPANS) return place->placed = false;
            u32 at = program_spans;
            for (; at && program_span[at - 1].lo > base; at--) program_span[at] = program_span[at - 1];
            program_span[at] = (ProgramSpan){ base, place->size, s, segment };
            program_spans++;
            bart_code_marks++;
        }
    }
    const u32 limit = c->kind == BARTFILE_SELECTOR ? place->start + cpu->seg[SEG_CS].limit + 1 : ~0u;
    if (fresh) place->limit = limit;
    else if (limit < place->limit) {
        place->limit = limit;
        memset(s->accepted + place->function, 0, place->functions);
        program_proofs_forget(s, place->function, place->functions, true);
        program_rows_drop();
    }
    program_at(s, segment);
    return true;
}

static bool program_reads(CPUI386 *cpu, u32 lin, u32 bytes, u32 want)
{
    u32 crc = 0;
    for (u32 n; bytes; lin += n, bytes -= n) {
        n = 4096 - (lin & 4095);
        if (n > bytes) n = bytes;
        const u8 *p = program_page(cpu, lin, n);
        if (!p) return false;
        crc = cle_crc32(crc, p, n);
    }
    return crc == want;
}

static bool program_sized(const ProgramSign *g, u32 size)
{
    return size - g->size < PROGRAM_SPARE || (size < g->size && g->size - size <= g->size / 4 && g->from + g->bytes <= size);
}

static u32 program_plain_seen(CPUI386 *cpu, u32 at)
{
    u32 seen = 0, word;
    const u8 *p = program_page(cpu, at, PROGRAM_SEEN);
    for (u32 i = 0; p && i < PROGRAM_SEEN; i += sizeof word) {
        memcpy(&word, p + i, sizeof word);
        seen = ((seen << 5 | seen >> 27) ^ word) * 0x9e3779b1u;
    }
    return seen;
}

enum { PROGRAM_OTHER, PROGRAM_LATER, PROGRAM_PLACED };

static int program_identify(CPUI386 *cpu, ProgramSelector *k, DosProgram *c, const ProgramSign *g)
{
    const u32 base = cpu->seg[SEG_CS].base, now = (u32)cpu->cycle;
    bart_checks++;
    if (!program_reads(cpu, base + g->from, g->bytes, g->crc)) return PROGRAM_OTHER;
    const bool placed = !program_waits(c, now) && program_settle(cpu, c, g->segment, base);
    k->known = true;
    k->segment = g->segment;
    k->slot = placed ? c->slot : NULL;
    k->owner = placed ? NULL : c;
    k->sign = placed ? NULL : g;
    k->tried = now | 1;
    k->wait = program_waits(c, now) ? program_until(c, now, PROGRAM_AGAIN) : PROGRAM_AGAIN;
    return placed ? PROGRAM_PLACED : PROGRAM_LATER;
}

static bool program_by_selector(CPUI386 *cpu)
{
    const struct I386Segment *cs = &cpu->seg[SEG_CS];
    ProgramSelector *k = program_selector_of(cs->sel, false);
    const u32 now = (u32)cpu->cycle;
    const bool same = k->sel == cs->sel && k->base == cs->base && k->limit == cs->limit && k->cr3 == cpu->cr3;
    if (same && k->known && k->slot) {
        ProgramPlace *place = &k->slot->place[k->segment - 1];
        if (place->placed && place->origin + place->start == cs->base) {
            program_at(k->slot, k->segment);
            return true;
        }
    } else if (same && !k->slot) {
        if (k->known && program_recent(now, k->tried, k->wait)) return false;
        const int is = k->sign ? program_identify(cpu, k, k->owner, k->sign) : PROGRAM_OTHER;
        if (is != PROGRAM_OTHER) return is == PROGRAM_PLACED;
        if (k->known && !k->segment && program_recent(now, k->scanned, PROGRAM_WAIT) && program_plain_seen(cpu, k->at) == k->seen) {
            k->tried = now | 1;
            return false;
        }
    }
    const u32 at = (cs->base + cpu->next_ip) & ~(PROGRAM_SEEN - 1);
    *k = (ProgramSelector){ .sel = cs->sel, .base = cs->base, .limit = cs->limit, .cr3 = cpu->cr3, .tried = now | 1, .wait = PROGRAM_AGAIN, .scanned = now, .at = at, .seen = program_plain_seen(cpu, at) };
    u32 owners = 0;
    for (DosProgram *c = programs; c; c = c->next) {
        if (c->kind != BARTFILE_SELECTOR) continue;
        int is = PROGRAM_OTHER;
        for (const ProgramSign *g = c->sign; is == PROGRAM_OTHER && g < c->sign + c->nsign; g++)
            if (program_sized(g, cs->limit + 1)) is = program_identify(cpu, k, c, g);
        if (is == PROGRAM_PLACED) return true;
        owners += is == PROGRAM_LATER;
    }
    k->known = true;
    if (owners > 1) k->owner = NULL, k->sign = NULL, k->wait = PROGRAM_AGAIN;
    return false;
}

static bool program_most(u32 good, u32 all) { return (good < 3 ? 2 : 4) * good > all; }

static bool program_asks(CPUI386 *cpu, const ProgramSlot *s, u32 segment, u32 base)
{
    const ProgramPlace *const place = &s->place[segment - 1];
    const u32 origin = base - place->start;
    u32 object[BARTFILE_OBJECTS], good = 0, all = 0;
    if (!program_objects(cpu, s, segment, origin, object)) return false;
    for (u32 f = place->function; f < place->function + place->functions; f++) {
        u32 from, bytes, size = 0, crc = 0;
        bool same = true;
        for (BartfileRanges r = bartfile_dos_ranges(&s->file, f); bartfile_dos_range(&r, &from, &bytes); size += bytes)
            same = same && program_sum_at(cpu, &s->file, origin, object, from, bytes, &crc, program_page);
        if (size < PROGRAM_MARK_LEAST || bartfile_dos_crc(&s->file, f) == program_zeros(size)) continue;
        all++;
        good += same && crc == bartfile_dos_crc(&s->file, f);
    }
    return program_most(good, all);
}

static bool program_fits_at(CPUI386 *cpu, const DosProgram *c, u32 segment, u32 base)
{
    u32 good = 0, all = 0;
    for (const ProgramSign *g = c->sign; g < c->sign + c->nsign; g++)
        if (g->segment == segment) {
            all++;
            good += program_reads(cpu, base + g->from, g->bytes, g->crc);
        }
    return program_most(good, all) || (good > 1 && c->slot && program_asks(cpu, c->slot, segment, base));
}

static bool program_held(CPUI386 *cpu, u32 base, u32 size)
{
    for (const ProgramSpan *g = program_span; g < program_span + program_spans; g++)
        if ((g->lo - base < size || base - g->lo < g->n) && program_fits_at(cpu, g->slot->owner, g->segment, g->lo)) return true;
    return false;
}

static void program_neighbours(CPUI386 *cpu, DosProgram *c)
{
    const ProgramSlot *s = c->slot;
    for (u32 i = 0; i < s->file.head.nsegment; i++) {
        if (!s->place[i].placed) continue;
        const u32 base = s->place[i].origin + s->place[i].start, end = (base + s->place[i].size + 3) & ~3u;
        for (u32 k = 0; k < s->file.head.nsegment; k++) {
            if (s->place[k].placed) continue;
            const u32 before = (base - s->place[k].size) & ~3u, at = program_fits_at(cpu, c, k + 1, end) ? end : program_fits_at(cpu, c, k + 1, before) ? before : 0;
            if (!at || program_held(cpu, at, s->place[k].size) || !program_settle(cpu, c, k + 1, at)) continue;
            program_neighbours(cpu, c);
            return;
        }
    }
}

static u32 program_end(u32 ram)
{
    u32 i = program_spans;
    while (i && program_span[i - 1].lo >= ram) i--;
    const u32 end = i ? program_span[i - 1].lo + program_span[i - 1].n : 0;
    return end < ram ? end : ram;
}

static u32 program_map_page(CPUI386 *cpu, u32 page)
{
    enum { OPEN = 7, READ = 0x20 };
    const u32 table = program_map.table[page >> 10];
    if (!table) return 0;
    const u32 pde = ((const u32 *)(cpu->phys_mem + (program_map.table[PROGRAM_MAP_TABLES] << 12)))[program_map.top * PROGRAM_MAP_TABLES + (page >> 10)];
    const u32 pte = ((const u32 *)(cpu->phys_mem + (table << 12)))[page & 1023], at = cpui386_host(pte & ~4095u);
    if ((pte & OPEN) != OPEN || at >> 12 < BART_MOVE_FROM || at >> 12 >= BART_MOVE_PAGES || at >= (u32)cpu->phys_mem_size || bart_page_is_watched(at)) return 0;
    return at | (pde & READ ? pte & PROGRAM_MAP_USED : 0);
}

static void program_map_watch(CPUI386 *cpu)
{
    enum { OPEN = 7, LARGE = 0x80 };
    const u32 root = cpui386_host(cpu->cr3 & ~4095u);
    program_map_change();
    if (root < (u32)cpu->phys_mem_size) {
        program_map.table[PROGRAM_MAP_TABLES] = root >> 12;
        for (u32 i = 0; i < PROGRAM_MAP_TABLES; i++) {
            const u32 pde = ((const u32 *)(cpu->phys_mem + root))[program_map.top * PROGRAM_MAP_TABLES + i], at = cpui386_host(pde & ~4095u);
            if ((pde & (OPEN | LARGE)) == OPEN && at < (u32)cpu->phys_mem_size) program_map.table[i] = at >> 12;
        }
    }
    for (u32 i = 0; i <= PROGRAM_MAP_TABLES; i++) if (program_map.table[i]) program_watch(cpu, program_map.table[i]);
}

static u32 program_map_free(const CPUI386 *cpu, u32 from, u32 most)
{
    u32 n = 0;
    while (n < most && from + n < BART_MOVE_PAGES && from + n < (u32)cpu->phys_mem_size >> 12 && !bart_page_is_watched((from + n) << 12)) n++;
    return n;
}

static bool program_map_take(CPUI386 *cpu, u32 page, u32 to, u32 placed, u32 n)
{
    const u32 is = program_map_page(cpu, page), at = is >> 12;
    if ((is & PROGRAM_MAP_USED) != PROGRAM_MAP_USED) return false;
    if (at == to) return true;
    if (bart_stays || at - placed < n || to < BART_MOVE_FROM || !program_map_free(cpu, to, 1)) return false;
    bart_swap_pages(cpu, at, to);
    return true;
}

static void program_map_moved(CPUI386 *cpu)
{
    if (program_map.moves == bart_moves) return;
    program_map.moves = bart_moves;
    tlb_clear(cpu);
    ftlb_check(cpu);
}

static void program_map_grow(CPUI386 *cpu)
{
    u32 from = program_open_ram.lo >> 12, to = from + ((program_open_ram.bytes + 3) >> 12), at = (u32)((program_open_ram.at + program_open_ram.lo - (uintptr_t)cpu->phys_mem) >> 12);
    if (from == to) return;
    while (to % PROGRAM_MAP_PAGES && program_map_take(cpu, to % PROGRAM_MAP_PAGES, at + to - from, at, to - from)) to++;
    while (from % PROGRAM_MAP_PAGES && program_map_take(cpu, (from - 1) % PROGRAM_MAP_PAGES, at - 1, at, to - from)) from--, at--;
    program_open_ram.lo = from << 12;
    program_open_ram.bytes = ((to - from) << 12) - 3;
    program_map_moved(cpu);
}

static void program_map_order(CPUI386 *cpu, u32 from, u32 n, u32 to)
{
    if (to < BART_MOVE_FROM || program_map_free(cpu, to, n) < n) {
        u32 best = 0;
        for (u32 at = BART_MOVE_FROM, room; at < BART_MOVE_PAGES && best < n; at += room + 1) if ((room = program_map_free(cpu, at, n)) > best) best = room, to = at;
        n = best;
    }
    for (u32 i = 0; i < n; i++) program_map_take(cpu, from + i, to + i, 0, 0);
}

static void program_map_search(CPUI386 *cpu)
{
    for (bool ordered = bart_stays;; ordered = true) {
        struct { u32 from, n, at; } open = { 0 }, whole = { 0 }, run = { 0 }, all = { 0 };
        for (u32 page = 0; page <= PROGRAM_MAP_PAGES; page++) {
            const u32 is = page < PROGRAM_MAP_PAGES ? program_map_page(cpu, page) : 0, at = is >> 12;
            if (is && !all.n++) all.from = page;
            if (!is) {
                if (all.n > whole.n) whole = all;
                all.n = 0;
            }
            const bool used = (is & PROGRAM_MAP_USED) == PROGRAM_MAP_USED;
            if (used && run.n && at == run.at + run.n) run.n++;
            else {
                if (run.n > open.n) open = run;
                run.from = page;
                run.at = at;
                run.n = used;
            }
        }
        program_map.pages = whole.n;
        program_open_ram.lo = program_map.top << BARTFILE_LINEAR_BITS | open.from << 12;
        program_open_ram.bytes = open.n ? (open.n << 12) - 3 : 0;
        program_open_ram.at = (uintptr_t)cpu->phys_mem + (open.at << 12) - program_open_ram.lo;
        if (ordered) return;
        program_map_order(cpu, whole.from, whole.n, open.from - whole.from < whole.n ? open.at - (open.from - whole.from) : 0);
        if (program_map.moves == bart_moves) return;
        program_map_moved(cpu);
    }
}

static void program_map_close(void)
{
    program_map_change();
    program_map.ready = false;
    program_open_ram.bytes = 0;
    if (program_map.rest > PROGRAM_MAP_REST) program_map.rest = PROGRAM_MAP_REST;
}

static noinline void program_map_find(CPUI386 *cpu)
{
    const u32 top = program->lo >> BARTFILE_LINEAR_BITS, now = (u32)cpu->cycle;
    const bool same = program_map.ready && program_map.top == top && program_map.cr3 == cpu->cr3 && program_map.moves == bart_moves;
    if (same && program_map.gen == tlb_gen) return;
    if (program_map.ready && (!same || program_map.changed)) program_map_close();
    if (program_map.ready) program_map_grow(cpu);
    program_map.gen = tlb_gen;
    if (program_map.ready && !program_map.split && (program_open_ram.bytes + 3) >> 12 >= program_map.pages) return;
    if (now - program_map.tried < program_map.rest) return;
    const u32 had = program_map.ready ? program_open_ram.bytes : 0;
    program_map.top = top;
    program_map.cr3 = cpu->cr3;
    program_map.moves = bart_moves;
    if (!program_map.ready) program_map_watch(cpu);
    program_map_search(cpu);
    program_map.rest = !program_map.ready || program_open_ram.bytes > had ? PROGRAM_MAP_REST : program_map.rest < PROGRAM_MAP_MOST ? 2 * program_map.rest : program_map.rest;
    program_map.tried = now;
    program_map.gen = tlb_gen;
    program_map.ready = true;
    program_map.changed = program_map.split = false;
}

static void program_open_find(CPUI386 *cpu)
{
    const u32 top = (u32)cpu->phys_mem_size;
    if (aot_paged) {
        if (program_open_ram.marks || !program_learns) program_map_close();
        program_open_ram.marks = 0;
        if (program_learns) program_map_find(cpu);
        return;
    }
    if (program_open_ram.marks == bart_code_marks + 1 && program_open_ram.at == (uintptr_t)cpu->phys_mem) return;
    program_open_ram.marks = bart_code_marks + 1;
    u32 lo = program_end(top), page = top >> 12;
    while (page > lo >> 12 && !bart_page_is_watched((page - 1) << 12)) page--;
    if (page > (lo + 4095) >> 12) lo = page << 12;
    if (lo < 0x110000) lo = 0x110000;
    program_open_ram.lo = lo;
    program_open_ram.bytes = lo < top - 3 ? top - 3 - lo : 0;
    program_open_ram.at = (uintptr_t)cpu->phys_mem;
}

static bool program_video(CPUI386 *cpu)
{
    static u32 gen, root;
    static bool good;
    if (!(cpu->cr0 & CR0_PG)) return true;
    if (cpu->flags & VM) return !aot_paged;
    if (good && gen == tlb_gen && root == cpu->cr3) return true;
    gen = tlb_gen;
    root = cpu->cr3;
    const u32 need = cpu->cpl == 3 ? 0x67 : 0x63, pd = root & ~4095u;
    if (pd > (u32)cpu->phys_mem_size - 4096 || !direct_page(cpu, pd)) return good = false;
    const u32 pde = pload32(cpu, cpui386_host(pd)), pt = pde & ~4095u;
    if ((pde & need & ~0x40u) != (need & ~0x40u) || (pde & 0x80) || pt > (u32)cpu->phys_mem_size - 4096 || !direct_page(cpu, pt)) return good = false;
    for (u32 page = 0xa0; page < 0xb0; page++)
        if ((pload32(cpu, cpui386_host(pt) + 4 * page) & (~4095u | need)) != (page << 12 | need)) return good = false;
    return good = true;
}

static const ProgramSpan *program_span_of(u32 lin)
{
    u32 a = 0, b = program_spans;
    while (a < b) {
        const u32 m = (a + b) / 2;
        if (lin < program_span[m].lo) b = m;
        else if (lin - program_span[m].lo < program_span[m].n) return &program_span[m];
        else a = m + 1;
    }
    return NULL;
}

static bool program_again(CPUI386 *cpu, u32 ip)
{
    for (DosProgram *c = program_flats; c; c = c->flat) {
        if (!c->slot) continue;
        for (u32 i = 0; i < c->slot->file.head.nsegment; i++) {
            const ProgramPlace *place = &c->slot->place[i];
            const u32 base = place->origin + place->start;
            if (place->placed || !place->origin || ip - base >= place->size || !program_fits_at(cpu, c, i + 1, base) || !program_settle(cpu, c, i + 1, base)) continue;
            return true;
        }
    }
    return false;
}

static bool program_by_address(CPUI386 *cpu)
{
    ProgramMiss *const miss = program_miss;
    const u32 ip = cpu->next_ip, now = (u32)cpu->cycle, turn = (ip ^ ip >> 8) & (PROGRAM_MISSES - 1);
    const ProgramSpan *span = program_spans_paged == !!(cpu->cr0 & CR0_PG) ? program_span_of(ip) : NULL;
    if (span) {
        program_at(span->slot, span->segment);
        return true;
    }
    if (miss[turn].ip == ip && miss[turn].cr3 == cpu->cr3 && program_recent(now, miss[turn].tried, PROGRAM_AGAIN)) return false;
    miss[turn] = (ProgramMiss){ ip, cpu->cr3, now & ~1u };
    u32 room = 4096 - (ip & 4095);
    const u8 *p = program_page(cpu, ip, room);
    if (!p) return false;
    if (program_again(cpu, ip)) return true;
    if (room > PROGRAM_MARK_MOST) room = PROGRAM_MARK_MOST;
    bart_checks++;
    for (DosProgram *c = program_flats; c; c = c->flat) c->ask = program_waits(c, now) ? c->nsign : 0;
    for (u32 crc = 0, done = 0, n;; done = n) {
        n = room + 1;
        for (const DosProgram *c = program_flats; c; c = c->flat) if (c->ask < c->nsign && c->sign[c->ask].bytes < n) n = c->sign[c->ask].bytes;
        if (n > room) break;
        crc = cle_crc32(crc, p + done, n - done);
        for (DosProgram *c = program_flats; c; c = c->flat) {
            const ProgramSign *g = NULL;
            for (; c->ask < c->nsign && c->sign[c->ask].bytes == n; c->ask++) if (c->sign[c->ask].crc == crc) g = &c->sign[c->ask];
            if (!g || g->from > ip || program_waits(c, now)) continue;
            const u32 base = ip - g->from;
            if (!program_fits_at(cpu, c, g->segment, base) || !program_settle(cpu, c, g->segment, base)) continue;
            program_neighbours(cpu, c);
            program_at(c->slot, g->segment);
            return true;
        }
    }
    u32 left = PROGRAM_AGAIN, waiting = 0;
    for (const DosProgram *c = program_flats; c; c = c->flat) {
        if (!program_waits(c, now)) continue;
        left = program_until(c, now, left);
        waiting = 1;
    }
    miss[turn] = (ProgramMiss){ ip, cpu->cr3, ((now + left - PROGRAM_AGAIN) & ~1u) | waiting };
    return false;
}

static u32 program_signs(CPUI386 *cpu, const DosProgram *c, u32 rs)
{
    u32 good = 0;
    for (const ProgramSign *g = c->sign; g < c->sign + c->nsign; g++) good += program_reads(cpu, ((c->base + rs) << 4) + g->from, g->bytes, g->crc);
    return good;
}

static bool program_holds_key(CPUI386 *cpu, ProgramSlot *s, BartfileBlock *b)
{
    program = s;
    const u32 key = program_key(cpu->seg[SEG_CS].sel, cpu->next_ip);
    return bartfile_dos_before(&s->file, key, b) && bartfile_dos_segment(&s->file, b->key) == bartfile_dos_segment(&s->file, key);
}

static bool program_wrote(CPUI386 *cpu, ProgramSlot *s, u32 lin)
{
    BartfileBlock b;
    return program_holds_key(cpu, s, &b) && program_covers(b.function, lin - s->origin, lin - s->origin + 1) && program_same(cpu, b.function);
}

static ProgramSlot *program_copy(CPUI386 *cpu, ProgramSlot *from)
{
    ProgramSlot *s;
    const u32 n = from->file.head.nfunction, pages = (from->file.high - from->file.low) / 4096 + 2;
    u32 used = 0, k = 1;
    for (const ProgramSlot *t = program_slot; t < program_slot + PROGRAM_SLOTS; t++) if (t->owner && t->first_slot == from) used |= 1u << t->copies;
    while (used >> k & 1) k++;
    if (k == PROGRAM_COPIES) return NULL;
    do for (s = program_slot; s < program_slot + PROGRAM_SLOTS && s->owner; s++);
    while (s == program_slot + PROGRAM_SLOTS && program_yield(cpu));
    if (s == program_slot + PROGRAM_SLOTS || !from->owner) return NULL;
    *s = (ProgramSlot){ .file = from->file, .owner = from->owner, .first_slot = from, .copies = k, .patch = from->patch + k * PROGRAM_PATCHES, .place = from->place + k, .frame = from->frame + k * pages, .owner_of = from->owner_of, .patched = from->patched ? from->patched + 2 * k * BARTFILE_PATCHES : NULL };
    s->accepted = from->accepted + n * k;
    s->proof = from->proof + program_proofs(s) * k;
    program_proofs_forget(s, 0, n, false);
    return s;
}

static ProgramSlot *program_settle_real(CPUI386 *cpu, DosProgram *c, u32 rs)
{
    ProgramSlot *s = c->slot;
    for (ProgramSlot *t = program_slot; t < program_slot + PROGRAM_SLOTS; t++) if (t->owner == c && t->place && t->place->placed && t->rs == rs) return t;
    if (!s) {
        program_want(c, (c->base + rs) << 4, c->size);
        program_open(cpu, c);
        return NULL;
    }
    if (s->place->placed) {
        ProgramSlot *gone = NULL;
        for (ProgramSlot *t = program_slot; !gone && t < program_slot + PROGRAM_SLOTS; t++) if (t->owner == c && !program_signs(cpu, c, t->rs)) gone = t;
        s = gone ? gone : program_copy(cpu, s);
        for (ProgramSlot *t = program_slot; !s && t < program_slot + PROGRAM_SLOTS; t++) if (t->owner == c && (u32)cpu->cycle - t->used >= PROGRAM_IDLE) s = gone = t;
        if (!s) return NULL;
        if (gone) {
            for (int i = 0; i < PROGRAM_SELECTORS; i++) if (program_selector[i].slot == s) program_selector[i] = (ProgramSelector){ 0 };
            program_ask_places(s);
            program_unmark(s, s->place);
        }
    }
    program = s;
    s->rs = rs;
    s->segment = 1;
    s->origin = (s->file.dos.base + rs) << 4;
    s->lo = s->origin + s->file.low;
    s->n = s->file.high - s->file.low;
    *s->place = (ProgramPlace){ .origin = s->origin, .start = s->file.low, .size = s->n, .limit = ~0u, .gen = tlb_gen, .functions = s->file.head.nfunction, .placed = true };
    s->epoch = aot_code_check_epoch;
    s->used = (u32)cpu->cycle;
    program_clear();
    program_rows_drop();
    s->place->turn = ++program_places;
    program_ask_places(s);
    for (ProgramSelector *k = program_selector; k < program_selector + PROGRAM_SELECTORS; k++) if (k->slot && !k->limit && (k->slot->lo - s->lo < s->n || s->lo - k->slot->lo < k->slot->n)) *k = (ProgramSelector){ 0 };
    bart_event("BART active %s shift=%d v86=%d\n", c->path, (int)rs, !!(cpu->flags & VM));
    return s;
}

static bool program_shifted(CPUI386 *cpu)
{
    return (cpu->flags & (VM | 0x3000)) == (VM | 0x3000) && (cpu->cr0 & CR0_PG) && !aot_map_ok(cpu);
}

static bool program_home(CPUI386 *cpu, u32 lo, u32 n)
{
    static u32 gen, known_lo, known_n;
    static bool home;
    if (!program_shifted(cpu)) return true;
    if (gen == tlb_gen && known_lo == lo && known_n == n) return home;
    gen = tlb_gen;
    known_lo = lo;
    known_n = n;
    home = true;
    for (u32 page = lo >> 12; home && page <= (lo + n - 1) >> 12; page++) home = bart_hma_page_ok(cpu, page << 12);
    return home;
}

static ProgramPlain *program_plain_of(CPUI386 *cpu, u32 sel, u32 lin, u32 now)
{
    static u32 turn;
    const u32 key = (lin >> 12) << 16 | sel;
    ProgramPlain *const set = program_plain + (key * 0x9e3779b1u >> 26) * PROGRAM_PLAIN_WAYS, *free = NULL;
    for (ProgramPlain *p = set; p < set + PROGRAM_PLAIN_WAYS; p++) {
        if (!p->key) free = p;
        else if ((p->key & 0x1ffffff) == key) return (p->key >> 31 ? now - p->seen >> 31 : program_plain_seen(cpu, (lin & ~4095u) + (p->key >> 25) * PROGRAM_SEEN) == p->seen) ? NULL : p;
    }
    return free ? free : set + turn++ % PROGRAM_PLAIN_WAYS;
}

static void program_plain_keep(CPUI386 *cpu, ProgramPlain *plain, u32 sel, u32 lin, u32 now, u32 wait, DosProgram *owner)
{
    const u32 part = wait ? !!owner : (lin & 4095) / PROGRAM_SEEN;
    *plain = (ProgramPlain){ (u32)!!wait << 31 | part << 25 | (lin >> 12) << 16 | sel, wait ? now + wait : program_plain_seen(cpu, (lin & ~4095u) + part * PROGRAM_SEEN), owner, owner ? owner->met : NULL };
}

static bool program_expected(u32 lin)
{
    const DosProgram *const c = program_loading ? program_loading->owner : NULL;
    for (int i = 0; c && i < PROGRAM_WANTS; i++) if (lin - c->want[i].lo < c->want[i].n) return true;
    return false;
}

static bool program_reaches(u32 lin)
{
    for (const ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) if (s->owner && !program_system(s->file.dos.kind) && lin - s->lo < s->n) return true;
    return false;
}

static DosProgram *program_met(CPUI386 *cpu, u32 sel, u32 lin)
{
    for (DosProgram *c = programs; c; c = c->next) {
        if (!c->met) continue;
        const u32 at = (c->base + sel - c->met->segment) << 4;
        if (lin - at >= c->size) continue;
        bart_checks++;
        if (program_reads(cpu, at + c->met->from, c->met->bytes, c->met->crc)) return c;
    }
    return NULL;
}

static bool program_by_paragraph(CPUI386 *cpu)
{
    const struct I386Segment *cs = &cpu->seg[SEG_CS];
    const u32 now = (u32)cpu->cycle, lin = cs->base + cpu->next_ip;
    ProgramSelector *k = program_selector_of(cs->sel, true);
    if (k->known && !k->limit && k->sel == cs->sel && k->slot && (lin - k->slot->lo < k->slot->n || !program_reaches(lin))) {
        if (lin - k->slot->lo >= k->slot->n || !program_home(cpu, k->slot->lo, k->slot->n)) return false;
        program = k->slot;
        program_active = program->owner;
        return true;
    }
    if (cs->base != cs->sel << 4) return false;
    ProgramPlain *plain = program_plain_of(cpu, cs->sel, lin, now);
    if (!plain) return false;
    u32 wait = 0;
    DosProgram *waiting = NULL;
    ProgramSlot *found = NULL, *newest = NULL;
    const bool expected = program_expected(lin);
    if (plain->owner && (plain->key & 0x1ffffff) == ((lin >> 12) << 16 | cs->sel)) plain->owner->met = plain->sign;
    DosProgram *const met = expected ? NULL : program_met(cpu, cs->sel, lin);
    for (ProgramSlot *s = program_slot; !found && s < program_slot + PROGRAM_SLOTS; s++)
        if (s->owner && !program_system(s->file.dos.kind) && lin - s->lo < s->n) {
            const bool home = program_home(cpu, s->lo, s->n);
            if (home && program_wrote(cpu, s, lin)) found = s;
            else if (home && !met && (!newest || s->place->turn > newest->place->turn) && 2 * program_signs(cpu, s->owner, s->rs) > s->owner->nsign) newest = s;
            else if (!met && program_holds_key(cpu, s, &(BartfileBlock){ 0 })) wait = PROGRAM_WAIT;
        }
    if (!found && expected) return false;
    for (DosProgram *c = programs; !found && c; c = c->next) {
        if (met && c != met) continue;
        if (program_system(c->kind) || (newest && newest->owner == c)) continue;
        for (const ProgramSign *g = met ? met->met : c->sign; g < c->sign + c->nsign; g++) {
            const u32 rs = cs->sel - g->segment;
            if (lin - ((c->base + rs) << 4) >= c->size) continue;
            bart_checks++;
            if (!program_reads(cpu, ((c->base + rs) << 4) + g->from, g->bytes, g->crc)) continue;
            if (!program_home(cpu, (c->base + rs) << 4, c->size)) {
                wait = wait ? wait : PROGRAM_WAIT;
                continue;
            }
            if (!program_waits(c, now) && !(found = program_settle_real(cpu, c, rs))) program_refuse(cpu, c);
            if (found) {
                c->met = NULL;
                break;
            }
            wait = program_until(c, now, wait ? wait : PROGRAM_WAIT);
            waiting = c;
            c->met = g;
            break;
        }
    }
    if (!found && !waiting) found = newest;
    if (!found) {
        program_plain_keep(cpu, plain, cs->sel, lin, now, wait, waiting);
        return false;
    }
    if (k->known && !k->limit && k->sel == cs->sel && k->slot && k->slot != found) program_places++;
    *k = (ProgramSelector){ .sel = cs->sel, .slot = found, .known = true };
    return lin - found->lo < found->n && program_by_paragraph(cpu);
}

static u32 program_ahead = ~0u;

static bool program_resumes(const CPUI386 *cpu) { return program_real(cpu) && program_ahead == (cpu->seg[SEG_CS].sel << 16 | (cpu->next_ip & 0xffff)); }

static bool program_owns(CPUI386 *cpu)
{
    if (program_stepping) return false;
    if (program_loading && bartfile_ready()) program_arrive(cpu);
    if (program_resumes(cpu)) return true;
    if (program_real(cpu)) return program_paragraphs && (program_mode(cpu, BARTFILE_PARAGRAPH) || program_shifted(cpu)) && program_by_paragraph(cpu);
    if (cpu->code16) return program_segments && program_mode(cpu, BARTFILE_SELECTOR) && program_by_selector(cpu);
    const u32 flags = cpu->flags & (VM | TF | 0x10000);
    if (program_kept.slot == program && program && program_kept.changes == seg_changes && program_kept.segment == program->segment && cpu->next_ip - program->lo < program->n &&
        program_kept.cr0 == cpu->cr0 && program_kept.flags == flags) return true;
    if (!program_flats || !program_mode(cpu, BARTFILE_FLAT) || !program_by_address(cpu)) return false;
    program_kept.slot = program;
    program_kept.changes = seg_changes;
    program_kept.segment = program->segment;
    program_kept.cr0 = cpu->cr0;
    program_kept.flags = flags;
    return true;
}

static void program_besides_share(void);

static bool program_check(CPUI386 *cpu)
{
    static u32 last;
    const u32 now = (u32)cpu->cycle;
    if (now - last >= PROGRAM_SLEEP / 8) {
        last = now;
        program_besides_share();
        for (ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) {
            if (!s->awake || (!s->stored && s->beside <= s->proven + s->paid) || now - s->used < PROGRAM_SLEEP) continue;
            s->paid += s->beside;
            program = s;
            program_unmark(s, s->place);
            program_clear();
            s->awake = s->stored = false;
        }
    }
    if (program_active && now - program_active->slot->used >= PROGRAM_IDLE) program_active = NULL;
    return program_active;
}

static u32 program_accepted(void);

static void program_lose(u32 function)
{
    ProgramProof *const p = program_proof(program, function);
    program->proven -= program->accepted[function];
    program->accepted[function] = 0;
    if (p) p->first = 0;
    program_rows_drop();
}

static void program_forget(u32 from, u32 to, const u8 *bytes, u32 function, u32 functions)
{
    for (ProgramPatch *p = program->patch; p < program->patch + PROGRAM_PATCHES; p++) {
        if (p->from != from || p->bytes != to - from) continue;
        program_hit |= p->n != 0;
        if (p->good && !memcmp(p->was + p->first, bytes + p->first, p->last - p->first)) return;
        for (int i = 0; i < p->n; i++) program_lose(p->function[i]);
        p->good = false;
        return;
    }
    bool known = false;
    for (u32 at = from >> 12; at <= (to - 1) >> 12; at++) known |= program->pages[at >> 5] >> (at & 31) & 1;
    ProgramPatch now = { .from = from };
    u32 n = 0;
    for (u32 f = function; known && f < function + functions; f++) {
        if (!program_touched(f, from, to) || !program_covers(f, from, to)) continue;
        if (n < PROGRAM_OWNERS) now.function[n] = (u16)f;
        n++;
        program_hit = true;
        program_lose(f);
    }
    if (!known || n > PROGRAM_OWNERS || to - from > PROGRAM_PATCH || (!n && program_system(program->file.dos.kind))) return;
    now.bytes = now.first = (u8)(to - from);
    now.n = (u8)n;
    for (u32 i = 0; i < n; i++) {
        u32 at, size;
        for (BartfileRanges r = bartfile_dos_ranges(&program->file, now.function[i]); bartfile_dos_range(&r, &at, &size);) {
            if (from >= at + size || to <= at) continue;
            const u32 first = at > from ? at - from : 0, last = (at + size < to ? at + size : to) - from;
            if (first < now.first) now.first = (u8)first;
            if (last > now.last) now.last = (u8)last;
        }
    }
    if (now.first > now.last) now.first = now.last;
    program->patch[program->turn++ % PROGRAM_PATCHES] = now;
}

typedef bool ProgramVisit(CPUI386 *cpu, ProgramPlace *place, u32 from, u32 to, const u8 *bytes);

typedef struct {
    u32 page, places, n;
    struct { u16 slot, place, at; } home[PROGRAM_HOME];
} ProgramHomes;

static const ProgramHomes *program_homes_of(u32 page)
{
    static ProgramHomes homes[PROGRAM_HOMES];
    ProgramHomes *const h = &homes[page % PROGRAM_HOMES];
    if (h->page == page && h->places == program_places + program_frames) return h;
    h->page = page;
    h->places = program_places + program_frames;
    h->n = 0;
    for (const ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
        for (u32 k = 0; s->place && k < s->file.head.nsegment; k++)
            for (u32 i = 0; i < s->place[k].size / 4096 + 2; i++) {
                if (s->frame[s->place[k].frame + i] != page) continue;
                if (h->n < PROGRAM_HOME) h->home[h->n] = (__typeof__(*h->home)){ (u16)(s - program_slot), (u16)k, (u16)i };
                h->n++;
            }
    return h;
}

static void program_besides_share(void)
{
    for (ProgramGap *g = program_gap; g < program_gap + PROGRAM_GAPS; g++) {
        if (!g->stores) continue;
        const ProgramHomes *const h = program_homes_of(g->from >> 12);
        for (u32 i = 0; i < h->n && i < PROGRAM_HOME; i++) program_slot[h->home[i].slot].beside += g->stores;
        g->stores = 0;
    }
}

static bool program_visit_at(CPUI386 *cpu, ProgramSlot *s, u32 k, u32 i, u32 from, u32 to, ProgramVisit *visit)
{
    if (!s->place || k >= s->file.head.nsegment) return false;
    ProgramPlace *const place = &s->place[k];
    const u32 page = from >> 12, lo = place->origin + place->start, straight = page - (lo >> 12), lin = ((lo >> 12) + i) << 12;
    if (!place->placed || i >= place->size / 4096 + 2 || s->frame[place->frame + i] != page) return false;
    if (!program_system(s->file.dos.kind) && lo + place->size <= 0xa0000 && (straight >= place->size / 4096 + 2 || s->frame[place->frame + straight] != page)) return false;
    u32 a = lin + (from & 4095), b = a + (to - from);
    if (a < lo) a = lo;
    if (b > lo + place->size) b = lo + place->size;
    if (a >= b || bartfile_dos_live(&s->file, a - place->origin, b - place->origin)) return false;
    program = s;
    return visit(cpu, place, a - place->origin, b - place->origin, cpu->phys_mem + (page << 12) + (a - lin));
}

static bool program_visit(CPUI386 *cpu, u32 from, u32 to, ProgramVisit *visit)
{
    ProgramSlot *const was = program;
    const ProgramHomes h = *program_homes_of(from >> 12);
    bool stop = false;
    if (h.n <= PROGRAM_HOME)
        for (u32 n = 0; !stop && n < h.n; n++) stop = program_visit_at(cpu, program_slot + h.home[n].slot, h.home[n].place, h.home[n].at, from, to, visit);
    else
        for (ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
            for (u32 k = 0; !stop && s->place && k < s->file.head.nsegment; k++)
                for (u32 i = 0; !stop && i < s->place[k].size / 4096 + 2; i++) stop = program_visit_at(cpu, s, k, i, from, to, visit);
    program = was;
    return stop;
}

static bool program_visit_forget(CPUI386 *cpu, ProgramPlace *place, u32 from, u32 to, const u8 *bytes)
{
    u32 end;
    const u32 first = program_owners(place, from, to, &end);
    program->stored |= (u32)cpu->cycle - program->used >= PROGRAM_SLEEP;
    program_forget(from, to, bytes, end ? first : place->function, end ? end - first : 0);
    return false;
}

static bool program_visit_patch(CPUI386 *cpu, ProgramPlace *place, u32 from, u32 to, const u8 *bytes)
{
    (void)cpu, (void)bytes;
    if (!(program->pages[from >> 17] >> (from >> 12 & 31) & 1)) return false;
    u32 end;
    for (u32 f = program_owners(place, from, to, &end); f < end; f++)
        if (program->accepted[f] && program_touched(f, from, to) && program_covers(f, from, to)) return true;
    return false;
}

static bool program_beside(CPUI386 *cpu, u32 from, u32 to);

static bool program_patches(CPUI386 *cpu, u32 lin, u32 n)
{
    if (!bart_code_watch) return false;
    for (u32 size; n; lin += size, n -= size) {
        const u32 page = lin >> 12;
        uintptr_t at = lin;
        size = 4096 - (lin & 4095) < n ? 4096 - (lin & 4095) : n;
        if (!aot_paged && lin - 0xa0000 < 0x20000) continue;
        if (aot_paged || lin >= 0xa0000) {
            if (ftlb[page & (FTLB_N - 1)].wtag == page) continue;
            const u8 *p = aot_fast_page(cpu, lin, (int)size, 1);
            at = (uintptr_t)(p - cpu->phys_mem);
            if (!p || at >= (uintptr_t)cpu->phys_mem_size) continue;
        }
        if (bart_page_is_watched((u32)at) && !program_beside(cpu, (u32)at, (u32)at + size) && program_visit(cpu, (u32)at, (u32)at + size, program_visit_patch)) return true;
    }
    return false;
}

static u32 program_asked[2];

static bool program_visit_around(CPUI386 *cpu, ProgramPlace *place, u32 from, u32 to, const u8 *bytes)
{
    const u32 moved = (u32)(bytes - cpu->phys_mem) - from;
    u32 end, at, n;
    for (u32 f = program_owners(place, from, to, &end); f < end; f++) {
        if (!program_touched(f, from, to)) continue;
        for (BartfileRanges r = bartfile_dos_ranges(&program->file, f); bartfile_dos_range(&r, &at, &n);) {
            if (at >= to || at + n <= from) continue;
            const u32 low = (at > from ? at : from) + moved, high = (at + n < to ? at + n : to) + moved;
            if (high <= program_asked[0]) program_around.from = high > program_around.from ? high : program_around.from;
            else if (low >= program_asked[1]) program_around.to = low < program_around.to ? low : program_around.to;
            else {
                program_around.from = low;
                program_around.to = high;
                return program_around.covered = true;
            }
        }
    }
    return false;
}

static ProgramGap *program_gap_of(u32 from, u32 to)
{
    static u32 last;
    for (u32 i = 0; i < PROGRAM_GAPS; i++) {
        ProgramGap *const g = &program_gap[(last + i) % PROGRAM_GAPS];
        if (g->places != program_places || !(g->covered ? from < g->to && to > g->from : from >= g->from && to <= g->to)) continue;
        last += i;
        return g;
    }
    return NULL;
}

static bool program_covered(CPUI386 *cpu, u32 from, u32 to)
{
    static u32 turn;
    const ProgramGap *const g = program_gap_of(from, to);
    if (g) return g->covered;
    const u32 page = from & ~4095u;
    if (to > page + 4096) return program_covered(cpu, from, page + 4096) || program_covered(cpu, page + 4096, to);
    program_around = (ProgramGap){ page, page + 4096, program_places, 0, false };
    program_asked[0] = from;
    program_asked[1] = to;
    program_visit(cpu, page, page + 4096, program_visit_around);
    program_gap[turn++ % PROGRAM_GAPS] = program_around;
    return program_around.covered;
}

static bool program_beside(CPUI386 *cpu, u32 from, u32 to)
{
    static u8 misses;
    ProgramGap *const g = program_gap_of(from, to);
    if (g) {
        g->stores++;
        return !g->covered;
    }
    return !(++misses % PROGRAM_STORES) && !program_covered(cpu, from, to);
}

static noinline void program_written(CPUI386 *cpu)
{
    if (bart_code_writes - program_writes_seen > BART_CODE_QUEUE) {
        aot_code_check_epoch++;
        program_map_change();
    } else
        for (u32 i = program_writes_seen; i != bart_code_writes; i++) {
            const u32 at = i & (BART_CODE_QUEUE - 1);
            if (program_map_table(bart_code_written[at])) program_map_written(bart_code_from[at], bart_code_to[at]);
            if (program_beside(cpu, bart_code_from[at], bart_code_to[at])) continue;
            program_hit = false;
            program_visit(cpu, bart_code_from[at], bart_code_to[at], program_visit_forget);
            if (!program_hit) program_gap_drop(bart_code_from[at], bart_code_to[at]);
        }
    for (u32 i = bart_code_writes - program_writes_seen > BART_CODE_QUEUE ? bart_code_writes - BART_CODE_QUEUE : program_writes_seen; i != bart_code_writes; i++)
        bart_code_page_seen(bart_code_written[i & (BART_CODE_QUEUE - 1)]);
    program_writes_seen = bart_code_drained = bart_code_writes;
}

static const u32 *program_page_table(CPUI386 *cpu, u32 page)
{
    enum { USED = 0x21, LARGE = 0x80 };
    if (!(cpu->cr0 & CR0_PG) || cpu->cpl) return NULL;
    const u32 pde = *(const u32 *)(cpu->phys_mem + cpui386_host(cpu->cr3 & ~4095u) + (page >> 10) * 4);
    return (pde & (USED | LARGE)) == USED && (pde & ~4095u) < (u32)cpu->phys_mem_size ? (const u32 *)(cpu->phys_mem + cpui386_host(pde & ~4095u)) : NULL;
}

static noinline void program_remapped(CPUI386 *cpu, ProgramPlace *place)
{
    enum { USED = 0x21 };
    const u32 lo = place->origin + place->start;
    place->gen = tlb_gen;
    place->user = cpu->cpl == 3;
    u32 *const first = &program->frame[place->frame], *const end = first + place->size / 4096 + 2;
    const u32 *table = NULL;
    u32 page = lo >> 12;
    for (u32 *frame = first; frame < end; frame++, page++) {
        if (frame == first || !(page & 1023)) table = program_page_table(cpu, page);
        if (!*frame) continue;
        const u32 pte = table ? table[page & 1023] : 0;
        if ((pte & USED) == USED && cpui386_host(pte) >> 12 == *frame) continue;
        const u8 *p = program_page(cpu, page << 12, 1);
        if (p && (u32)(p - cpu->phys_mem) >> 12 == *frame && program_fetched(cpu, page)) continue;
        *frame = 0;
        const u32 from = (page << 12) < lo ? place->start : (page << 12) - place->origin, to = from + 4096;
        for (u32 f = place->function; f < place->function + place->functions; f++)
            if (program_touched(f, from, to)) program_lose(f);
    }
}

static void program_mapped(CPUI386 *cpu)
{
    ProgramPlace *place = &program->place[program->segment - 1];
    if (place->gen != tlb_gen || (cpu->cpl == 3 && !place->user)) program_remapped(cpu, place);
}

static bool program_ready(CPUI386 *cpu, u32 function, u32 ip)
{
    extern uint32_t i8257_memory_writes;
    static u32 writes;
    const bool system = program_system(program->file.dos.kind);
    if (writes != i8257_memory_writes) {
        aot_code_check_epoch++;
        program_map_change();
    }
    writes = i8257_memory_writes;
    if (system) {
        const u32 page = (cpu->seg[SEG_CS].base + ip) >> 12;
        if (ftlb[page & (FTLB_N - 1)].rtag != page) aot_fast_page(cpu, cpu->seg[SEG_CS].base + ip, 1, 0);
    }
    if (program_writes_seen != bart_code_writes) program_written(cpu);
    if (system || program->lo + program->n > 0xa0000) program_mapped(cpu);
    if (program->epoch != aot_code_check_epoch) {
        program->epoch = aot_code_check_epoch;
        program_clear();
    }
    if (program->accepted[function]) return true;
    ProgramProof *proof = program_proof(program, function);
    if (proof && proof->first) return false;
    if (proof && proof->tries >= PROGRAM_TRIES) {
        proof->tries = (u8)(proof->tries + 1 < PROGRAM_PAUSE ? proof->tries + 1 : PROGRAM_TRIES - 1);
        return false;
    }
    if (program_same(cpu, function)) {
        program_proof(program, function)->tries = 0;
        return true;
    }
    proof = program_proof_new(program, function);
    proof->tries++;
    if (!proof->first) return false;
    bart_changed++;
    if (program->file.dos.kind == BARTFILE_SELECTOR) program_selector_of(cpu->seg[SEG_CS].sel, false)->known = false;
    if (!system && !program_signs(cpu, program->owner, program->rs))
        for (int i = 0; i < PROGRAM_SELECTORS; i++) if (program_selector[i].slot == program) program_selector[i] = (ProgramSelector){ 0 };
    if (program_flat() && !program_fits_at(cpu, program->owner, program->segment, program->lo)) program_unplace(program, program->segment);
    return false;
}

static bool program_chains(void) { return program->file.dos.kind == BARTFILE_PARAGRAPH && program->lo < 0x100000; }

static u32 program_writable(CPUI386 *cpu, u32 page)
{
    if (!(cpu->cr0 & CR0_PG)) return page;
    const u32 needs = cpu->cpl == 3 ? 7 : 3;
    u32 pde, pte;
    memcpy(&pde, cpu->phys_mem + cpui386_host(cpu->cr3 & ~4095u) + (page >> 10) * 4, 4);
    if ((pde & needs) != needs || pde & 0x80 || pde >= (u32)cpu->phys_mem_size) return ~0u;
    memcpy(&pte, cpu->phys_mem + cpui386_host(pde & ~4095u) + (page & 1023) * 4, 4);
    return (pte & (needs | 0x40)) == (needs | 0x40) ? cpui386_host(pte) >> 12 : ~0u;
}

static void program_patched_words(CPUI386 *cpu, u32 *tag)
{
    static u32 gen, cr0, cr3, cpl;
    const bool other = program_patched != program, shared = other && program_patched && program_patched->patched && program_patched->file.dos.kind == BARTFILE_PARAGRAPH && program->file.dos.kind == BARTFILE_PARAGRAPH;
    const bool stale = !program_learns || !program->patched || (shared ? program_patched : program)->places != program_places || (aot_paged && !program_flat());
    if (shared) program_patched->places = 0;
    else if (other && program_patched && program_patched->patched) memcpy(program_patched->patched, tag, 4 * BARTFILE_PATCHES);
    if (stale && !program_tags_clear) memset(tag, 0xff, 4 * BARTFILE_PATCHES);
    else if (!stale && other && !shared) memcpy(tag, program->patched, 4 * BARTFILE_PATCHES);
    program_tags_clear = stale;
    program->places = program_places;
    program_patched = program;
    program_tag = tag;
    if (stale || !program_flat() || (!other && gen == tlb_gen && cr0 == cpu->cr0 && cr3 == cpu->cr3 && cpl == cpu->cpl)) return;
    gen = tlb_gen, cr0 = cpu->cr0, cr3 = cpu->cr3, cpl = cpu->cpl;
    u32 page = ~0u, now = ~0u;
    for (u32 i = 0; i < BARTFILE_PATCHES; i++) {
        if (tag[i] == ~0u) continue;
        if ((tag[i] << 2 >> 14) != page) now = program_writable(cpu, page = tag[i] << 2 >> 14);
        if (now != program->patched[BARTFILE_PATCHES + i]) tag[i] = ~0u;
    }
}

static void program_linear_find(CPUI386 *cpu, u32 *word, u32 top)
{
    u32 *const filled = &word[BARTFILE_FILLED / 4];
    static struct { u32 gen, marks, places, top; uword cr0, cr3; const void *rows; } last;
    if (last.top == top && last.gen == tlb_gen && last.marks == bart_code_marks && last.places == program_places && last.cr0 == cpu->cr0 && last.cr3 == cpu->cr3 && last.rows == ftlb) return;
    if (*filled || last.places != program_places || last.top != top) {
        memset(program_linear, 0, BARTFILE_LINEAR_PAGES * sizeof *program_linear);
        bart.live.linear_clears++;
    }
    *filled = 0;
    word[BARTFILE_WORDS_MASK / 4] = BARTFILE_WHOLE_WORD;
    last.top = top, last.gen = tlb_gen, last.marks = bart_code_marks, last.places = program_places, last.cr0 = cpu->cr0, last.cr3 = cpu->cr3, last.rows = ftlb;
}

static const ProgramSlot *program_last;
static u32 program_last_segment;

static ProgramPlace *program_here(void) { return &program->place[program->segment - 1]; }

static bool program_knows(void) { return program_here()->known_turn == program_rows_turn; }

static u32 program_slot_of(const ProgramSlot *s) { return (u32)(s - program_slot); }

static u32 *program_known_from(void) { return program_rows.row + 2 * program_here()->known; }

static void program_table(void)
{
    if (program_knows()) return;
    if (program_rows_apart == PROGRAM_APARTS) {
        program_rows_drop();
        program_rows_apart = 0;
        program_rows_turn++;
    }
    program_here()->known = 2 * program_rows_apart++;
    program_here()->known_turn = program_rows_turn;
}

static void program_close(u32 *word, u32 linear)
{
    const u32 top = program->lo >> BARTFILE_LINEAR_BITS;
    word[BARTFILE_OPEN / 4] = linear - (top << (BARTFILE_LINEAR_BITS - 9));
    word[BARTFILE_OPEN_BYTES / 4] = 0;
    word[BARTFILE_OPEN_AT / 4] = top << BARTFILE_LINEAR_BITS;
}

static bool program_linked;

static void program_links_check(void)
{
    static u32 epoch, places;
    if (epoch == aot_code_check_epoch && places == program_places) return;
    epoch = aot_code_check_epoch;
    places = program_places;
    program_linked = false;
    for (int i = 0; i < PROGRAM_SLOTS; i++) program_rows.link[i][BARTFILE_LINK_ARRIVE] = 0;
}

static void program_reach_check(const CPUI386 *cpu)
{
    if (program->reach_gen == tlb_gen && program->reach_cpl == cpu->cpl) return;
    program->reach_gen = tlb_gen;
    program->reach_cpl = cpu->cpl;
    for (; program->reached; program->reached &= program->reached - 1) program->reach[BARTFILE_REACH_WORDS * __builtin_ctzll(program->reached) + BARTFILE_REACH_SLOT] = 0;
}

static u32 program_reach_at(void);
static u32 program_rows_at(const u32 *row);

static void program_words(u32 *word, u32 accepted, u32 entries, u32 pages, u32 video, u32 linear, u32 known)
{
    if (program_flat()) program_open_find(aot_cpu);
    program_patched_words(aot_cpu, word + BARTFILE_PATCHED / 4);
    word[BARTFILE_ACCEPTED / 4] = accepted;
    word[BARTFILE_ENTRIES / 4] = entries;
    word[BARTFILE_SETS / 4] = program->file.sets - 1;
    const u32 sel = aot_s.sel[SEG_CS];
    const bool chains = program_chains();
    word[BARTFILE_FROM / 4] = program->rs;
    word[BARTFILE_ONLY / 4] = sel;
    word[BARTFILE_LINKS / 4] = program_flat() ? program_reach_at() : chains && !aot_paged ? program_rows_at(*program_rows.link) : 0;
    word[BARTFILE_AT_SLOT / 4] = 0;
    if (program_flat()) word[BARTFILE_FROM / 4] = program->segment << 20;
    else if (program->file.dos.kind == BARTFILE_SELECTOR) word[BARTFILE_FROM / 4] = sel - program->segment;
    else if (!chains) word[BARTFILE_ENTRIES / 4] = 0;
    if (program_linked) program_links_check();
    word[BARTFILE_PAGES / 4] = pages;
    word[BARTFILE_VIDEO / 4] = video;
    word[BARTFILE_KNOWN / 4] = known;
    if (!program_flat()) return;
    program_reach_check(aot_cpu);
    program_linear_find(aot_cpu, word, program->lo >> BARTFILE_LINEAR_BITS);
    if (!program_open_ram.bytes) {
        program_close(word, linear);
        return;
    }
    word[BARTFILE_OPEN / 4] = program_open_ram.lo;
    word[BARTFILE_OPEN_BYTES / 4] = program_open_ram.bytes;
    word[BARTFILE_OPEN_AT / 4] = (u32)program_open_ram.at;
}

#ifdef BUILD_ESP32
static u32 *const program_word = aot_storage.word;
static u32 program_accepted(void) { return (u32)program->accepted; }
static u32 program_entries(void) { return (u32)program->file.entry; }
static u32 program_reach_at(void) { return (u32)program->reach; }
static u32 program_rows_at(const u32 *row) { return (u32)row; }
static u32 program_enter(AotState *s, u32 at)
{
    static const u32 closed[offsetof(VgaWindow, marks) / 4];
    program_words(program_word, program_accepted(), program_entries(), (u32)ftlb, program_video(aot_cpu) ? (u32)pc_video_window(aot_cpu->cb.iomem) : (u32)closed, (u32)program_linear, (u32)program_known_from());
    return ((u32 (*)(AotState *, u32))(BARTFILE_ADDRESS + program->file.at + program->file.word[BARTFILE_ENTER]))(s, at);
}
#else
#include "dos-bartfile-rv.h"
#endif

static void aot_vga_lend(void)
{
    program_word[BARTFILE_PORTS / 4] = aot_vga.pair >> (BARTFILE_GRAPHICS_PORT - VGA_PORTS) & aot_vga.pair >> (BARTFILE_SEQUENCER_PORT - VGA_PORTS) & 1;
    program_word[BARTFILE_STATUS / 4] = aot_vga.open >> (BARTFILE_STATUS_PORT - VGA_PORTS) & 1 ? BARTFILE_STATUS_PORT : 0;
}

static void program_store_beside(u32 from, u32 to, u32 at, u32 *low, u32 *high)
{
    if (to > 0xa0000) return;
    if (from > at) *high = from < *high ? from : *high;
    else if (to > *low) *low = to;
}

static void program_store_window(AotState *s)
{
    static struct { u32 from, low, high; } room[4];
    static u32 next;
    const u32 ram = s->ram_end, end = program_end(ram), stack = s->base[SEG_SS] + (s->r[4] & 0xffff), at = stack < ram ? stack : ram - 1;
    u32 i = 0;
    if (!program_room_known) memset(room, 0, sizeof room);
    program_room_known = true;
    while (i < 4 && (at < room[i].from || at >= room[i].high)) i++;
    if (i == 4) {
        u32 low = 0, high = 0xa0000;
        for (const ProgramSlot *p = program_slot; p < program_slot + PROGRAM_SLOTS; p++) {
            const bool apart = !p->owner || !p->proof || program_system(p->file.dos.kind) || (p->lo & ~15u) >= high || ((p->lo + p->n + 15) & ~15u) <= low;
            const u32 proofs = apart ? 0 : program_proofs(p);
            for (const ProgramProof *f = p->proof; f < p->proof + proofs; f++)
                if (f->first) program_store_beside(p->origin + ((f->first - 1) << 4), p->origin + ((f->last + 1) << 4), at, &low, &high);
            for (u32 k = 0; !apart && k < p->losts; k++) program_store_beside(p->origin + (p->lost[k].from << 4), p->origin + ((p->lost[k].to + 1) << 4), at, &low, &high);
            for (u32 k = 0; p->place && program_system(p->file.dos.kind) && k < p->file.head.nsegment; k++)
                for (u32 i = 0; i < p->place[k].size / 4096 + 2; i++) {
                    const u32 page = p->frame[p->place[k].frame + i];
                    if (page) program_store_beside(page << 12, (page + 1) << 12, at, &low, &high);
                }
        }
        i = next++ & 3;
        room[i].from = low < at ? low : at;
        room[i].low = low;
        room[i].high = high;
    }
    const u32 low = room[i].low > end ? room[i].low : end;
    s->store_from = low < ram ? low : ram;
    program_word[BARTFILE_STORE_TO / 4] = room[i].high - 3 < ram ? room[i].high - 3 : ram;
}

static void program_learn(CPUI386 *cpu, u32 a, u32 n)
{
    static u8 misses[BARTFILE_PATCHES];
    const u32 i = a & (BARTFILE_PATCHES - 1);
    if (!program_learns || !program || !program->patched || ++misses[i] % PROGRAM_STORES || a >> 30 || (a & 4095) + n > 4096) return;
    if (!program_flat() && (aot_paged || a >= 0xa0000 - n)) return;
    const u32 page = program_flat() ? program_writable(cpu, a >> 12) : a >> 12, at = page << 12 | (a & 4095);
    if (page == ~0u || (program_flat() && !bart_page_is_watched(at))) return;
    program_word[BARTFILE_PATCHED / 4 + i] = program_covered(cpu, at, at + n) ? ~0u : a | (n >> 1) << 30;
    program_tags_clear = false;
    program->patched[BARTFILE_PATCHES + i] = page;
}

static u32 *program_row(u32 *known, u32 key) { return known[0] != key && known[2] == key ? known + 2 : known; }

static u32 *program_row_for(u32 *known, u32 key)
{
    static u32 turn;
    u32 *row = program_row(known, key);
    if (row[0] != key) row += 2 * (turn++ & 1);
    row[0] = key;
    return row;
}

static u32 *program_known(u32 sel, u32 ip, u32 *key)
{
    *key = program_flat() ? ip : sel << 16 | (ip & 0xffff);
    return program_row(program_known_from() + 2 * bartfile_known(*key), *key);
}

static void program_unknow(u32 sel, u32 ip)
{
    u32 key, *const known = program_known(sel, ip, &key);
    if (known[0] == key) known[0] = bartfile_unknown((u32)(known - program_rows.row) / 2);
}

static void program_take(CPUI386 *cpu, AotState *s)
{
    program->used = (u32)cpu->cycle;
    program->awake = !program_system(program->file.dos.kind);
    if (program->first_slot) program->first_slot->used = program->used;
    s->rs = program->rs;
    aot_code_lo = program->awake ? program->lo : 0;
    aot_code_n = program->awake ? program->n : 0;
}

static noinline void program_arrived(void)
{
    const u32 segment = program_word[BARTFILE_AT_SLOT / 4] >> 20;
    ProgramSlot *const now = program_slot + (program_word[BARTFILE_AT_SLOT / 4] & 0xfffff) - 1;
    program_word[BARTFILE_AT_SLOT / 4] = 0;
    if (segment) {
        program_at(now, segment);
        program_last_segment = segment;
        return;
    }
    if (now == program) return;
    program = now;
    program_active = program->owner;
    program_take(aot_cpu, &aot_s);
}

static inline void program_follow(void) { if (unlikely(program_word[BARTFILE_AT_SLOT / 4])) program_arrived(); }

static u32 program_run(AotState *s, u32 bank)
{
    const u32 ret = program_enter(s, BARTFILE_ADDRESS + program->file.at + bank);
    program_follow();
    if (ret != AOT_INTERP && ret != BARTFILE_RESUME) return ret;
    u32 left;
    const int ip = bartfile_dos_unit(&program->file, program_word[BARTFILE_PC / 4] - BARTFILE_ADDRESS - program->file.at, &left);
    if (ip < 0) {
        if (program_word[BARTFILE_PC / 4]) abort();
        program_unknow(s->sel[SEG_CS], s->eip);
        return ret;
    }
    if (program_word[BARTFILE_PC / 4] - BARTFILE_ADDRESS - program->file.at < program->file.built) s->eip = program_ip((u32)ip);
    else if (ret == AOT_INTERP) program_unknow(s->sel[SEG_CS], s->eip);
    if (ret == BARTFILE_RESUME) return AOT_LEAVE;
    s->steps += left;
    return ret;
}

static u32 program_stub(const ProgramSlot *s, u32 jump) { return AOT_M32(s->file.bank + BARTFILE_JUMPS + 4 * jump); }

static void program_join(ProgramSlot *from, u32 sel, u32 ip)
{
    const ProgramPlace *const place = &from->place[from->segment - 1];
    if (place->known_turn != program_rows_turn || !program_stub(from, BARTFILE_ACROSS)) return;
    u32 *const link = program_rows.link[program_slot_of(program)];
    program_links_check();
    link[BARTFILE_LINK_ACCEPTED] = program_accepted();
    link[BARTFILE_LINK_ENTRIES] = program_entries();
    link[BARTFILE_LINK_SETS] = program->file.sets - 1;
    link[BARTFILE_LINK_KNOWN] = program_rows_at(program_known_from());
    link[BARTFILE_LINK_RS] = program->rs;
    link[BARTFILE_LINK_SLOT] = program_slot_of(program) + 1;
    link[BARTFILE_LINK_ARRIVE] = program_stub(program, BARTFILE_ARRIVE);
    program_linked = true;
    const u32 key = sel << 16 | (ip & 0xffff);
    program_row_for(program_rows.row + 2 * (place->known + bartfile_known(key)), key)[1] = program_stub(from, BARTFILE_ACROSS) + 2 * program_slot_of(program);
}

static void program_objects_take(AotState *s)
{
    for (int i = 0; i < BARTFILE_OBJECTS; i++) s->object[i] = program->place[program->segment - 1].object[i];
    program_last_segment = program->segment;
}

static bool program_object(const CPUI386 *cpu, u32 ip)
{
    const ProgramSpan *span = program_shares(program) && program_spans_paged == !!(cpu->cr0 & CR0_PG) ? program_span_of(ip) : NULL;
    if (!span || span->slot != program) return false;
    program_at(span->slot, span->segment);
    return true;
}

static void program_reach(AotState *s, u32 segment)
{
    const ProgramPlace *const from = &program->place[segment - 1];
    program_table();
    program_objects_take(s);
    s->rs = program->rs;
    if (!program_learns || from->known_turn != program_rows_turn || !program_stub(program, BARTFILE_ACROSS) || (from->origin + from->start) >> BARTFILE_LINEAR_BITS != program->lo >> BARTFILE_LINEAR_BITS) return;
    const u32 at = BARTFILE_REACH_WORDS * (program->segment - 1);
    u32 *const reach = program->reach + at;
    program_reach_check(aot_cpu);
    reach[BARTFILE_REACH_RS] = program->rs;
    reach[BARTFILE_REACH_FROM] = program->segment << 20;
    reach[BARTFILE_REACH_KNOWN] = program_rows_at(program_known_from());
    reach[BARTFILE_REACH_SLOT] = program->segment << 20 | (program_slot_of(program) + 1);
    memcpy(reach + BARTFILE_REACH_OBJECT, s->object, 4 * BARTFILE_OBJECTS);
    program->reached |= 1ull << (program->segment - 1);
    program_row_for(program_rows.row + 2 * (from->known + bartfile_known(s->eip)), s->eip)[1] = program_stub(program, BARTFILE_ACROSS) + 2 * (program->segment - 1);
}

static void program_know(u32 sel, u32 ip, u32 bank)
{
    u32 key, *const known = program_known(sel, ip, &key);
    program_row_for(known, key)[1] = BARTFILE_ADDRESS + program->file.at + bank;
}

static bool program_entry(u32 sel, u32 ip, u32 *bank, u32 *function)
{
    return bartfile_dos_entry(&program->file, program_key(sel, ip), bank, function);
}

static bool program_builds(void) { return program_chains() && program->file.built != 0xffffffff; }

static u32 program_ahead_of(const AotState *s)
{
    const u32 sel = s->sel[SEG_CS];
    const ProgramSelector *k = program_selector_of(sel, true);
    const bool known = (k->known && k->sel == sel) || (sel << 4) + s->eip - program->lo < program->n;
    return !known ? sel << 16 | (s->eip & 0xffff) : ~0u;
}

static bool program_next(CPUI386 *cpu, AotState *s, u32 *bank, u32 *function)
{
    const u32 sel = s->sel[SEG_CS];
    const ProgramSelector *k = program_selector_of(sel, true);
    if (!k->known || k->limit || k->sel != sel || !k->slot) return program_builds() && bartfile_dos_entry(&program->file, BARTFILE_BUILT, bank, function);
    if (k->slot == program || k->slot->lo >= 0x100000 || (sel << 4) + s->eip - k->slot->lo >= k->slot->n) return false;
    program = k->slot;
    program_active = program->owner;
    program_take(cpu, s);
    program_table();
    return program_entry(sel, s->eip, bank, function);
}

static void program_only(CPUI386 *cpu, u32 from, u32 to)
{
    const u32 mask = program_flat() ? 0xfffff : 0xffff, key = program_key(cpu->seg[SEG_CS].sel, cpu->next_ip), first = key & ~mask;
    const u32 zero = cpu->seg[SEG_CS].base + cpu->next_ip - (key & mask), end = program->lo + program->n - zero;
    from = from > first ? from - first : 0;
    to = to - first > mask ? mask + 1 : to - first;
    fast_only_lo = zero + from;
    fast_only_n = (key & mask) < end ? (to < end ? to : end) - from : 0;
}

static void program_only_function(CPUI386 *cpu, u32 function)
{
    static struct { const DosProgram *owner; u32 function, from, bytes; } last[8], *l;
    static u8 turn;
    const u32 at = cpu->seg[SEG_CS].base + cpu->next_ip - program->origin;
    for (l = last; l < last + 8 && (l->owner != program->owner || l->function != function || at - l->from >= l->bytes); l++);
    if (l == last + 8) {
        l = &last[turn++ % 8];
        l->owner = program->owner;
        l->function = function;
        for (BartfileRanges r = bartfile_dos_ranges(&program->file, function); bartfile_dos_range(&r, &l->from, &l->bytes) && at - l->from >= l->bytes;);
        if (at - l->from >= l->bytes) l->from = at, l->bytes = 1;
    }
    fast_only_lo = program->origin + l->from;
    fast_only_n = l->bytes;
}

static bool program_builder(CPUI386 *cpu)
{
    ProgramSlot *last = NULL;
    for (ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
        if (s->awake && s->file.built != 0xffffffff && s->lo < 0x100000 && (!last || (u32)cpu->cycle - s->used < (u32)cpu->cycle - last->used)) last = s;
    if (last) program = last;
    return last;
}

static u32 program_mode_reason(const CPUI386 *cpu)
{
    if (!(cpu->cr0 & 1)) return BART_EXIT_REAL;
    if (cpu->flags & VM) return BART_EXIT_V86;
    if (cpu->code16) return cpu->cpl ? BART_EXIT_RING3_16 : BART_EXIT_RING0_16;
    return cpu->cpl ? BART_EXIT_RING3_32 : BART_EXIT_RING0_32;
}

static noinline void program_left(CPUI386 *cpu, u32 reason, u32 owner)
{
    bart_exit(&bart.live, cpu->seg[SEG_CS].base + cpu->next_ip, reason, owner, (u32)cpu->cycle, bart.live.native + program_native);
    bart.live.refusal = 0;
}

static noinline void program_stopped(const CPUI386 *cpu, u32 owner, bool deadline)
{
    BartLive *const l = &bart.live;
    l->stop_at = cpu->seg[SEG_CS].base + cpu->next_ip;
    l->stop_owner = (u8)owner;
    l->stop_open = 1;
    l->refusal = 0;
    if (deadline) l->deadlines++;
    else l->waits++;
}

enum { PROGRAM_MOVED = 1 << 16 };

static u32 program_resumed(const CPUI386 *cpu)
{
    const BartLive *const l = &bart.live;
    bart.live.stop_open = 0;
    return l->stop_owner + 1 + (l->stop_at != cpu->seg[SEG_CS].base + cpu->next_ip ? PROGRAM_MOVED : 0);
}

static noinline void program_left_outside(CPUI386 *cpu, u32 ran)
{
    program_left(cpu, ran & PROGRAM_MOVED ? BART_EXIT_INTERRUPT : program_mode_reason(cpu), (ran & 0xffff) - 1);
}

static int program_exec(CPUI386 *cpu, int stepcount)
{
    AotState *s = &aot_s;
    const unsigned long deadline = (unsigned long)cpu->cycle + stepcount;
    int left = stepcount;
    bool stepped = false;
    u32 ran = unlikely(bart.live.stop_open) ? program_resumed(cpu) : 0;
    ftlb_check(cpu);
    for (;;) {
        u32 bank = 0, function = 0;
        bool b = false, changed = false;
        const bool here = !program_resumes(cpu) && program_owns(cpu), system = here && program_system(program->file.dos.kind);
        const bool paging = system && (cpu->cr0 & CR0_PG), high = here && program->lo >= 0x100000, hma = high && program->file.dos.kind == BARTFILE_PARAGRAPH, remapped = here && !system && !aot_mode_allows_native(cpu);
        if (here && !(cpu->flags & (TF | (hma ? 0x10000 : 0))) && (!hma || cpu->sp_mask == 0xffff))
            b = program_entry(cpu->seg[SEG_CS].sel, cpu->next_ip, &bank, &function);
        const bool built = !here && program_mode(cpu, BARTFILE_PARAGRAPH) && !(cpu->flags & TF) && program_builder(cpu);
        if (built) b = bartfile_dos_entry(&program->file, BARTFILE_BUILT, &bank, &function);
        if (b) changed = !program_ready(cpu, function, cpu->next_ip);
        if (b && !changed) {
            u32 ret;
            if (program_last != program || program_last_segment != program->segment || !program_knows())
                if (program_flat()) program_objects_take(s);
            program_last = program;
            program_last_segment = program->segment;
            program_table();
            aot_take(cpu, left);
            program_take(cpu, s);
            if (built || !stepped) program_know(s->sel[SEG_CS], s->eip, bank);
            stepped = false;
            if (paging || remapped) s->ram_end = s->store_from = program_word[BARTFILE_STORE_TO / 4] = 0;
            else program_store_window(s);
#ifndef BUILD_ESP32
            if (ne_check && program->file.dos.kind != BARTFILE_PARAGRAPH) {
                bool stop;
                bart_calls++;
                program->owner->ran++;
                program_stepping = true;
                const bool step = program_compare(cpu, s, bank, left, &stop);
                left = (int)(deadline - cpu->cycle);
                if (!stop && step && left > 0) stop = !aot_interpret(cpu, 1);
                program_stepping = false;
                cpu->ifetch.paddr = 0;
                left = (int)(deadline - cpu->cycle);
                if (stop) return 0;
                if (left <= 0 || cpu->stop || fast_rescheduled || (cpu->intr && (cpu->flags & IF))) return 1;
                continue;
            }
#endif
#ifdef AOT_COUNT
            const u32 extra = aot_extra;
#endif
            aot_paged = paging || remapped;
            const struct I386Segment *const code = &cpu->seg[SEG_CS];
            const u32 code_base = code->base, code_selector = code->sel;
            for (;;) {
                bart_calls++;
#ifdef AOT_VERIFY
                ret = aot_run_verified(cpu, program_run, function, bank);
#else
                PROF_IN();
                ret = program_run(s, bank);
                PROF_OUT(0);
#endif
                if (ret != AOT_LEAVE || s->steps <= 0 || aot_waiting(s) || (system && (code->base != code_base || code->sel != code_selector || (cpu->flags & VM))) || (hma && s->sel[SEG_CS] != cpu->seg[SEG_CS].sel)) break;
                ProgramSlot *const from = program;
                const u32 segment = program_flat() && s->eip - program->lo >= program->n ? program->segment : 0;
                if (segment && !program_object(cpu, s->eip)) break;
                const bool own = program_flat() || (s->sel[SEG_CS] << 4) + s->eip - program->lo < program->n;
                if (own ? !program_entry(s->sel[SEG_CS], s->eip, &bank, &function) : !program_chains() || remapped || !program_next(cpu, s, &bank, &function)) break;
                if (!program_ready(cpu, function, s->eip)) break;
                if (segment) program_reach(s, segment);
                program_know(s->sel[SEG_CS], s->eip, bank);
                if (from != program) program_join(from, s->sel[SEG_CS], s->eip);
                if (!paging && !remapped) program_store_window(s);
            }
            aot_paged = false;
            aot_export(cpu);
            if (program_builds()) program_ahead = ret == AOT_INTERP || remapped ? ~0u : program_ahead_of(s);
            if (system) {
                cpu->ifetch.paddr = 0;
                ftlb_check(cpu);
            }
#ifdef AOT_COUNT
            program->owner->retired += (u32)(left - s->steps) - (aot_extra - extra);
            insns_native += (u32)(left - s->steps) - (aot_extra - extra);
#endif
            program->owner->ran += (u32)(left - s->steps);
            ran = program->owner->index + 1;
            program->owner->native += (u32)(left - s->steps);
            program_native += (u32)(left - s->steps);
            left = s->steps;
            cpu->cycle = deadline - left;
            if (left <= 0 || ((ret == AOT_LEAVE || cpu->repeating) && aot_waiting(s))) {
                program_stopped(cpu, ran - 1, left <= 0);
                return 1;
            }
            if (ret == AOT_LEAVE) continue;
        }
        const bool inside = here;
        stepped = b && !changed;
        if (unlikely(ran)) {
            const bool barred = !b && ((cpu->flags & (TF | (hma ? 0x10000 : 0))) || (hma && cpu->sp_mask != 0xffff));
            if (!inside) program_left_outside(cpu, ran);
            else program_left(cpu, stepped ? BART_EXIT_REFUSED + bart.live.refusal : changed ? BART_EXIT_CHANGED : barred ? BART_EXIT_BARRED : BART_EXIT_NO_ENTRY, (ran & 0xffff) - 1);
            ran = 0;
        }
        if (inside) {
            bart_single++;
            cpu->ifetch.paddr = 0;
            PROF_IN();
            program_stepping = true;
            if (changed) program_only_function(cpu, function);
            else if (!b && bank) program_only(cpu, function, bank);
            int most = left;
            if (b && !changed) most = 1;
            else if (!fast_only_n && left > PROGRAM_BURST) most = PROGRAM_BURST;
            fast_alone = most < left;
            const bool ok = aot_interpret(cpu, most);
            fast_alone = false;
            program_stepping = false;
            fast_only_n = 0;
            PROF_OUT(5);
            cpu->ifetch.paddr = 0;
            if (!ok) return 0;
            ftlb_check(cpu);
        } else {
            bart_outside++;
            PROF_IN();
            const bool ok = aot_interpret(cpu, left);
            PROF_OUT(4);
            if (!ok) return 0;
        }
        left = (int)(deadline - cpu->cycle);
        if (cpu->stop || fast_rescheduled || (cpu->intr && (cpu->flags & IF)) || left <= 0) return 1;
    }
}
