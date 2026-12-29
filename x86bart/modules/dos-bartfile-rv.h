#include "dos-primary-rv.h"
#include "check-blocks.h"

enum { PROGRAM_ACCEPTED = 0x60000000, PROGRAM_ENTRIES = 0x61000000, PROGRAM_PAGES = 0x62000000, PROGRAM_VIDEO = 0x63000000, PROGRAM_LINEAR = 0x64000000, PROGRAM_TABLE = 0x65000000, PROGRAM_APART = 0x80000, PROGRAM_NEAR = 0x20000000, PROGRAM_NEAR_BYTES = 0x1100000 };
static u8 *program_window;
static RvOp *program_ops;
static u32 *const program_word = primary_state;

void bartfile_close(BartfileProgram *p)
{
    if (p->rooms) memset(arena + p->room, 0xdd, p->rooms + p->banks);
    if (p->lent) memset(program_window + p->at, 0xdd, p->banks);
    memset(p, 0, sizeof *p);
}

bool bartfile_open(const char *path, BartfileProgram *out)
{
    if (!arena) arena = calloc(program_arena, ARENA_PAGE);
    const char *why = arena_read(path, out);
    if (why) printf("BART refused %s: %s\n", path, why);
    return !why;
}

static u32 program_read_cycles = 24;
static struct { BartfileProgram file; u32 from, cycles; bool good; } reading;

void bartfile_begin(const char *path, const BartfileProgram *room)
{
    reading.file = *room;
    reading.good = bartfile_open(path, &reading.file);
    reading.from = (u32)aot_cpu->cycle;
    reading.cycles = reading.file.head.size * program_read_cycles;
}

bool bartfile_ready(void) { return (u32)aot_cpu->cycle - reading.from >= reading.cycles; }

void bartfile_wait(void) { }

bool bartfile_take(BartfileProgram *out)
{
    *out = reading.file;
    return reading.good;
}

bool bartfile_map(BartfileProgram *p, u32 at, const void *const *abi, size_t calls)
{
    if (!program_window) program_window = calloc(1, PROGRAM_WINDOW);
    if (!program_ops) program_ops = calloc(PROGRAM_WINDOW / 2 + 1, sizeof *program_ops);
    if (!program_window || !program_ops || at + p->banks > PROGRAM_WINDOW) return false;
    p->at = at;
    u8 *const from = arena + p->room + p->rooms, *const to = program_window + p->at;
    const u32 bytes = p->banks;
    arena_shift(p);
    memcpy(to, from, bytes);
    memset(from, 0xdd, bytes);
    memset(program_ops + p->at / 2, 0, (bytes / 2 + 1) * sizeof *program_ops);
    for (u32 i = 0; i < calls; i++) memcpy(program_window + BARTFILE_ABI_OFFSET + 4 * i, &(u32){ PRIMARY_CALLS + 4 * i }, 4);
    p->bank = to;
    return p->lent = true;
}

static bool program_call(BartRv *m, u32 pc)
{
    enum {
#include "abi.h"
    };
    const u32 slot = (pc - PRIMARY_CALLS) / 4, *a = m->x + 11;
    if (ne_check && (slot == aot_port_read || slot == aot_port_write || (slot >= aot_write8 && slot <= aot_write32 && !program_system(program->file.dos.kind) && aot_patches(aot_cpu, a[0], 1 << (slot - aot_write8))))) {
        m->x[10] = slot == aot_port_read ? 0 : AOT_INTERP;
        m->x[11] = AOT_INTERP;
        return true;
    }
    if (ne_check && slot >= aot_write8 && slot <= aot_write32) ne_note(m->context, a[0], 1 << (slot - aot_write8));
    return primary_call(m, pc);
}

static u32 program_accepted(void) { return PROGRAM_ACCEPTED + program_slot_of(program) * PROGRAM_APART; }
static u32 program_entries(void) { return PROGRAM_ENTRIES + program_slot_of(program) * PROGRAM_APART; }
static u32 program_rows_at(const u32 *row) { return PROGRAM_TABLE + (u32)((const u8 *)row - (const u8 *)program_rows); }

static u32 program_enter(AotState *s, u32 at)
{
    static struct ftlb_entry none[FTLB_N];
    static VgaWindow dark;
    static u32 empty[BARTFILE_LINEAR_PAGES][2];
    const bool near = (u32)(uintptr_t)s->mem == PROGRAM_NEAR && !ne_check;
#ifdef AOT_VERIFY
    const bool seen = false;
#else
    const bool seen = near && program_video(aot_cpu);
#endif
    VgaWindow *const video = seen ? pc_video_window(aot_cpu->cb.iomem) : &dark;
    if (!none->rtag) memset(none, 0xff, sizeof none);
    BartRv m = {
        .payload = program_window, .size = PROGRAM_WINDOW, .ops = program_ops,
        .areas = 6,
        .area = {{RV_RAM, sizeof primary_state, (u8 *)primary_state, true},
                 {near ? PROGRAM_NEAR : PRIMARY_GUEST, near ? PROGRAM_NEAR_BYTES : PRIMARY_BYTES, s->mem, true},
                 {PROGRAM_PAGES, sizeof none, (u8 *)(near ? ftlb : none), false},
                 {PROGRAM_VIDEO, sizeof *video, (u8 *)video, true},
                 {PROGRAM_LINEAR, BARTFILE_LINEAR_PAGES * sizeof *program_linear, (u8 *)(near ? program_linear : empty), near},
                 {PROGRAM_TABLE, sizeof program_rows, (u8 *)program_rows, true}},
        .context = s, .call = program_call, .allow_misaligned = true,
    };
    for (const ProgramSlot *p = program_slot; p < program_slot + PROGRAM_SLOTS; p++) {
        if (p != program && !(p->owner && p->accepted && p->file.entry)) continue;
        const u32 apart = program_slot_of(p) * PROGRAM_APART;
        m.area[m.areas++] = (RvArea){PROGRAM_ACCEPTED + apart, p->file.head.nfunction, p->accepted, false};
        m.area[m.areas++] = (RvArea){PROGRAM_ENTRIES + apart, p->file.sets * BARTFILE_WAYS * BARTFILE_ENTRY, (u8 *)p->file.entry, false};
    }
#ifdef AOT_VERIFY
    program_learns = false;
#else
    program_learns = near;
#endif
    primary_leave(s);
    program_word[BARTFILE_MEM / 4] = near ? PROGRAM_NEAR : PRIMARY_GUEST;
    program_words(program_word, program_accepted(), program_entries(), PROGRAM_PAGES, PROGRAM_VIDEO, PROGRAM_LINEAR, program_rows_at(program_known_rows->row));
    if (!near) program_word[BARTFILE_LINKS / 4] = 0;
    if (!near) program_close(program_word, PROGRAM_LINEAR);
    m.x[1] = RV_END;
    m.x[2] = RV_RAM + sizeof primary_state;
    m.x[10] = RV_RAM;
    m.x[11] = at;
    if (!bart_rv_run(&m, BARTFILE_ADDRESS + program->file.at + program->file.word[BARTFILE_ENTER], 0x7fffffff)) {
        printf("RV32 execution failed at %04x:%04x pc=%x\n", s->sel[1], s->eip, m.pc);
        exit(EXIT_FAILURE);
    }
    primary_enter(s);
    return m.x[10];
}

static u32 program_run(AotState *s, u32 bank);

static bool program_compare(CPUI386 *cpu, AotState *s, u32 bank, int left, bool *stop)
{
    const NeOrigin origin = { program->owner->path, program->segment, program->rs, program_flat() };
    aot_paged = true;
    s->ram_end = s->store_from = program_word[BARTFILE_STORE_TO / 4] = 0;
    ne_stores = 0;
    static CPUI386 start;
    start = *cpu;
    const u32 extra = aot_extra, ret = program_run(s, bank);
    aot_paged = false;
    *cpu = start;
    seg_changes++;
    *stop = !ne_verify(cpu, &origin, s, ret, left - s->steps, aot_extra - extra);
    return ret == AOT_INTERP;
}

static void program_append_places(void)
{
    const char *path = getenv("BART_RV_SITES");
    FILE *f = path && program_ops ? fopen(path, "a") : NULL;
    for (const ProgramSlot *p = program_slot; f && p < program_slot + PROGRAM_SLOTS; p++)
        for (u32 i = 0; p->owner && p->file.lent && i < p->file.head.bank / 2; i++)
            if (program_ops[p->file.at / 2 + i].known) fprintf(f, "%s %x\n", p->owner->path, 2 * i);
    if (f) fclose(f);
}

void bart_programs(void (*each)(const char *path, unsigned long long ran))
{
    for (const DosProgram *c = programs; c; c = c->next) each(c->path, c->retired);
}

static void program_summary(void)
{
    program_append_places();
    for (const DosProgram *c = programs; c; c = c->next)
        if (c->retired) fprintf(stderr, "BART ran %s %llu\n", c->path, c->retired);
}

void bart_totals(unsigned long long *checked, unsigned long long *mismatches)
{
    *checked = ne_checked;
    *mismatches = ne_mismatch;
}
