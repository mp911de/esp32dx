#include "bartfile.h"

typedef struct NeFile {
    struct NeFile *next;
    char name[64];
    u8 *data;
    BartfileHeader head;
    const BartfileSegment *segment;
    const BartfileCover *cover;
    const BartfileSlot *slot;
    const u32 *function;
    u8 *bank;
    RvOp *ops;
    unsigned shift;
    unsigned long long retired;
} NeFile;
typedef struct {
    u32 sel, base, limit, cr3, epoch;
    NeFile *file;
    u32 segment;
} NeBinding;
enum { NE_BINDINGS = 256, NE_PAGES = 4096, NE_CALLS = 0x50000000 };
static NeFile *ne_files;
static NeBinding ne_binding[NE_BINDINGS];
static u32 ne_epoch = 1, ne_writes, ne_page[NE_PAGES], ne_pages, ne_sum[NE_PAGES];
static u16 ne_slot[1 << 20];
static u8 ne_bits[NE_PAGES][512];
static bool ne_stale[NE_PAGES];
static bool ne_on, ne_scanned, ne_stepping;
static unsigned long long ne_bound, ne_unknown, ne_differs, ne_changed, ne_calls, ne_steps;
static u32 ne_state[8192];

static void ne_summary(void) {
    unsigned used = 0, files = 0;
    for (NeFile *f = ne_files; f; f = f->next, files++) used += f->retired != 0;
    fprintf(stderr, "NE files=%u used=%u bound=%llu unknown=%llu differs=%llu changed=%llu calls=%llu steps=%llu\n", files, used,
            ne_bound, ne_unknown, ne_differs, ne_changed, ne_calls, ne_steps);
    for (NeFile *f = ne_files; f; f = f->next)
        if (f->retired) fprintf(stderr, "NE %s %llu\n", f->name, f->retired);
}

static bool ne_load(const char *name) {
    FILE *in = fopen(name, "rb");
    BartfileHeader h;
    static const char built[BARTFILE_FIRMWARE] = BART_FIRMWARE;
    if (!in) return false;
    bool ok = fread(&h, sizeof h, 1, in) == 1 && h.magic == BARTFILE_MAGIC && h.format == BARTFILE_FORMAT &&
              !memcmp(h.firmware, built, sizeof built) && h.address == BARTFILE_ADDRESS && h.nsegment && h.nsegment < 0x10000 &&
              h.nfunction && h.nfunction < 0x10000 && h.nslot >= 4 && !(h.nslot & (h.nslot - 1)) && h.bank >= 128 &&
              h.size < 64u << 20 && h.ncover < 1u << 24 && h.nslot < 1u << 24 &&
              h.size == sizeof h + h.nsegment * sizeof(BartfileSegment) + h.ncover * sizeof(BartfileCover) +
                            h.nslot * sizeof(BartfileSlot) + h.nfunction * 4ull + h.bank;
    NeFile *f = ok ? calloc(1, sizeof *f) : NULL;
    u8 *data = f ? malloc(h.size) : NULL;
    ok = data && !fseek(in, 0, SEEK_SET) && fread(data, 1, h.size, in) == h.size && fgetc(in) == EOF &&
         bart_crc32(0, data + BARTFILE_CHECKED, h.size - BARTFILE_CHECKED) == h.crc;
    fclose(in);
    if (ok) {
        f->data = data;
        f->head = h;
        f->segment = (const BartfileSegment *)(data + sizeof h);
        f->cover = (const BartfileCover *)(f->segment + h.nsegment);
        f->slot = (const BartfileSlot *)(f->cover + h.ncover);
        f->function = (const u32 *)(f->slot + h.nslot);
        f->bank = (u8 *)(f->function + h.nfunction);
        f->shift = 32;
        for (u32 v = h.nslot; v > 1; v /= 2) f->shift--;
        for (u32 i = 0; ok && i < h.nsegment; i++) {
            const BartfileSegment *g = &f->segment[i];
            ok = g->size <= 0x10000 && g->cover <= h.ncover && g->ncover <= h.ncover - g->cover;
            for (u32 k = 0; ok && k < g->ncover; k++)
                ok = f->cover[g->cover + k].offset <= f->cover[g->cover + k].last && f->cover[g->cover + k].last < g->size;
        }
        for (u32 i = 0; ok && i < h.nslot; i++)
            ok = !f->slot[i].key || (f->slot[i].function < h.nfunction && f->slot[i].key >> 16 <= h.nsegment);
        for (u32 i = 0; ok && i < h.nfunction; i++)
            ok = !(f->function[i] & 1) && f->function[i] - BARTFILE_ADDRESS <= h.bank - 4;
        f->ops = ok ? calloc(h.bank / 2 + 1, sizeof *f->ops) : NULL;
        ok = f->ops != NULL;
    }
    if (!ok) {
        free(data);
        free(f);
        printf("BART rejected %s\n", name);
        return false;
    }
    for (u32 i = 0; i < BARTFILE_ABI_SLOTS; i++) {
        const u32 to = NE_CALLS + 4 * i;
        memcpy(f->bank + BARTFILE_ABI + 4 * i, &to, 4);
    }
    snprintf(f->name, sizeof f->name, "%s", name);
    f->next = ne_files;
    ne_files = f;
    return true;
}

static void ne_scan(void) {
    ne_scanned = true;
    DIR *d = opendir(BART_DIR);
    struct dirent *e;
    char path[160];
    while (d && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n > 5 && !strcmp(e->d_name + n - 5, ".bart") &&
            snprintf(path, sizeof path, "%s/%s", BART_DIR, e->d_name) < (int)sizeof path)
            ne_on |= ne_load(path);
    }
    if (d) closedir(d);
    if (ne_on) atexit(ne_summary);
}

static u32 ne_page_sum(CPUI386 *cpu, u32 slot) {
    const u8 *page = cpu->phys_mem + ((size_t)ne_page[slot] << 12), *bits = ne_bits[slot];
    u32 crc = 0;
    for (u32 at = 0; at < 4096;) {
        u32 end = at;
        while (end < 4096 && (bits[end >> 3] >> (end & 7) & 1)) end++;
        if (end > at) crc = bart_crc32(crc, page + at, end - at);
        at = end + 1;
    }
    return crc;
}

static void ne_forget(void) {
    for (u32 i = 0; i < ne_pages; i++) {
        u32 page = ne_page[i];
        bart_code_pages[page >> 3] &= ~(1u << (page & 7));
        bart_code_dirty[page >> 3] &= ~(1u << (page & 7));
        ne_slot[page] = 0;
        memset(ne_bits[i], 0, sizeof ne_bits[i]);
    }
    ne_pages = 0;
}

static bool ne_written(CPUI386 *cpu) {
    u32 n = bart_code_writes - ne_writes;
    bool changed = n > 64;
    for (u32 i = 0; i < n && i < 64; i++) {
        u32 page = bart_code_written[(ne_writes + i) & 63], slot = ne_slot[page];
        bart_code_dirty[page >> 3] &= ~(1u << (page & 7));
        if (!slot || ne_page_sum(cpu, slot - 1) != ne_sum[slot - 1]) changed = true;
    }
    ne_writes = bart_code_writes;
    return changed;
}

static bool ne_same(CPUI386 *cpu, const NeFile *f, u32 segment, u32 base, bool mark) {
    const BartfileSegment *g = &f->segment[segment];
    u32 crc = 0;
    for (u32 k = 0; k < g->ncover; k++) {
        const BartfileCover *c = &f->cover[g->cover + k];
        for (u32 at = c->offset; at <= c->last;) {
            u32 lin = base + at, n = 4096 - (lin & 4095);
            if (n > c->last - at + 1u) n = c->last - at + 1u;
            const u8 *p = bart_ne_page(cpu, lin, n);
            if (!p) return false;
            if (mark) {
                u32 page = (u32)(p - cpu->phys_mem) >> 12, first = (u32)(p - cpu->phys_mem) & 4095;
                if (!ne_slot[page]) {
                    if (ne_pages == NE_PAGES) return false;
                    bart_code_pages[page >> 3] |= 1u << (page & 7);
                    ne_page[ne_pages++] = page;
                    ne_slot[page] = (u16)ne_pages;
                }
                u32 slot = ne_slot[page] - 1;
                for (u32 i = first; i < first + n; i++) ne_bits[slot][i >> 3] |= 1u << (i & 7);
                ne_stale[slot] = true;
            } else crc = bart_crc32(crc, p, n);
            at += n;
        }
    }
    return mark || crc == g->crc;
}

static bool ne_probe(CPUI386 *cpu, const NeFile *f, u32 segment, u32 base, u32 limit) {
    const BartfileSegment *g = &f->segment[segment];
    if (!g->ncover || g->size - 1 > limit) return false;
    const BartfileCover *c = &f->cover[g->cover];
    u32 n = c->last - c->offset + 1u, lin = base + c->offset;
    u8 bytes[BARTFILE_PROBE];
    if (n > BARTFILE_PROBE) n = BARTFILE_PROBE;
    for (u32 i = 0; i < n;) {
        u32 part = 4096 - ((lin + i) & 4095);
        if (part > n - i) part = n - i;
        const u8 *p = bart_ne_page(cpu, lin + i, part);
        if (!p) return false;
        memcpy(bytes + i, p, part);
        i += part;
    }
    if (bart_crc32(0, bytes, n) != g->probe) return false;
    if (ne_same(cpu, f, segment, base, false)) return true;
    ne_differs++;
    return false;
}

static NeBinding *ne_bind(CPUI386 *cpu) {
    const struct I386Segment *cs = &cpu->seg[SEG_CS];
    NeBinding *b = &ne_binding[(cs->sel >> 3) & (NE_BINDINGS - 1)];
    if (ne_writes != bart_code_writes && ne_written(cpu)) {
        ne_epoch++;
        ne_changed++;
        ne_forget();
    }
    bool same = b->sel == cs->sel && b->base == cs->base && b->limit == cs->limit && b->cr3 == cpu->cr3;
    if (same && (b->epoch == ne_epoch || !b->file)) return b->file ? b : NULL;
    NeFile *file = same ? b->file : NULL;
    u32 segment = b->segment;
    if (!file || !ne_probe(cpu, file, segment, cs->base, cs->limit)) {
        file = NULL;
        for (NeFile *f = ne_files; f && !file; f = f->next)
            for (segment = 0; segment < f->head.nsegment; segment++)
                if (ne_probe(cpu, f, segment, cs->base, cs->limit)) {
                    file = f;
                    break;
                }
    }
    if (file && !ne_same(cpu, file, segment, cs->base, true)) file = NULL;
    for (u32 i = 0; i < ne_pages; i++)
        if (ne_stale[i]) {
            ne_sum[i] = ne_page_sum(cpu, i);
            ne_stale[i] = false;
        }
    *b = (NeBinding){ cs->sel, cs->base, cs->limit, cpu->cr3, ne_epoch, file, segment };
    if (file) {
        bart_code_watch = true;
        ftlb_flush(cpu);
        ne_bound++;
    } else ne_unknown++;
    return file ? b : NULL;
}

static inline bool ne_owns(CPUI386 *cpu) {
    if (!ne_scanned) ne_scan();
    return ne_on && !ne_stepping && (cpu->cr0 & 0x80000001u) == 0x80000001u && !(cpu->flags & (VM | TF | 0x10000)) &&
           cpu->code16 && cpu->cpl == 3 && cpu->sp_mask == 0xffff && ne_bind(cpu);
}

static bool ne_reload(CPUI386 *cpu) { return ne_owns(cpu); }

static const BartfileSlot *ne_entry(const NeFile *f, u32 key) {
    for (u32 h = (key * BARTFILE_SLOT) >> f->shift;; h = (h + 1) & (f->head.nslot - 1)) {
        if (f->slot[h].key == key) return &f->slot[h];
        if (!f->slot[h].key) return NULL;
    }
}

static bool ne_abi(BartRv *m, u32 pc) {
    AotState *s = m->context;
    u32 *a = m->x + 11, n = (pc - NE_CALLS) / 4, r = 0;
    switch (pc - NE_CALLS < 4 * BARTFILE_ABI_SLOTS ? n : BARTFILE_ABI_SLOTS) {
    case 2: r = aot_ld8(s, a[0]); break;
    case 3: r = aot_ld16(s, a[0]); break;
    case 4: r = aot_ld32(s, a[0]); break;
    case 5: r = aot_ldw8(s, a[0]); break;
    case 6: r = aot_ldw16(s, a[0]); break;
    case 7: r = aot_ldw32(s, a[0]); break;
    case 8: aot_st8(s, a[0], a[1]); break;
    case 9: aot_st16(s, a[0], a[1]); break;
    case 10: aot_st32(s, a[0], a[1]); break;
    default: return false;
    }
    ne_state[148 / 4] = s->fault;
    m->x[10] = r;
    return true;
}

static u32 ne_call(NeFile *f, AotState *s, u32 function, u32 label) {
    BartRv m = {
        .payload = f->bank, .size = f->head.bank, .ops = f->ops, .areas = 1,
        .area = {{RV_RAM, sizeof ne_state, (u8 *)ne_state, true}},
        .context = s, .call = ne_abi, .loose = true,
    };
    memcpy(ne_state, s, 124);
    ne_state[132 / 4] = s->flags_mask;
    ne_state[144 / 4] = s->vm;
    ne_state[148 / 4] = 0;
    ne_state[156 / 4] = ne_state[160 / 4] = 0;
    memcpy(ne_state + 168 / 4, s->ok, sizeof s->ok);
    m.x[1] = RV_END;
    m.x[2] = RV_RAM + sizeof ne_state;
    m.x[10] = RV_RAM;
    m.x[11] = label;
    if (!bart_rv_run(&m, f->function[function], 0x7fffffff) || m.x[10] > AOT_FAULT) {
        printf("BART %s failed at %04x:%04x pc=%x\n", f->name, s->sel[1], s->eip, m.pc);
        exit(EXIT_FAILURE);
    }
    memcpy(s, ne_state, 124);
    return m.x[10];
}

static int ne_exec(CPUI386 *cpu, int stepcount) {
    AotState *s = &aot_s;
    unsigned long deadline = (unsigned long)cpu->cycle + stepcount;
    int left = stepcount;
    for (;;) {
        if (cpu->stop || (cpu->intr && (cpu->flags & IF)) || left <= 0 || !ne_owns(cpu)) return 1;
        NeBinding *b = ne_bind(cpu);
        const BartfileSlot *e = cpu->next_ip < 0x10000 ? ne_entry(b->file, (b->segment + 1) << 16 | cpu->next_ip) : NULL;
        u32 ret = AOT_INTERP;
        if (e) {
            aot_import(cpu);
            aot_paged = true;
            for (int i = 0; i < 6; i++)
                for (int k = 0; k < 6; k++) s->ok[i][k / 3][k % 3] = cpu->seg[i].ok[k / 3][k % 3];
            s->steps = left;
            u32 function = e->function, label = e->label;
            for (;;) {
                ne_calls++;
                ret = ne_call(b->file, s, function, label);
                if (s->steps <= 0 || ret >= AOT_INTERP || ne_writes != bart_code_writes) break;
                if (ret == AOT_CHAIN) {
                    function = s->next >> 16;
                    label = s->next & 0xffff;
                    if (function >= b->file->head.nfunction) break;
                    continue;
                }
                if (!(e = s->eip < 0x10000 ? ne_entry(b->file, (b->segment + 1) << 16 | s->eip) : NULL)) break;
                function = e->function;
                label = e->label;
            }
            aot_paged = false;
            if (ret == AOT_FAULT) {
                ret = AOT_INTERP;
                s->steps++;
            }
            aot_export(cpu);
            insns_native += (u32)(left - s->steps);
            b->file->retired += (u32)(left - s->steps);
            cpu->cycle = deadline - s->steps;
            left = s->steps;
            cpu->ifetch.paddr = 0;
            ftlb_check(cpu);
            if (ret != AOT_INTERP) continue;
        }
        ne_steps++;
        ne_stepping = true;
        cpu->ifetch.paddr = 0;
        bool ok = aot_fast(cpu, 1);
        cpu->ifetch.paddr = 0;
        ne_stepping = false;
        if (!ok) return 0;
        ftlb_check(cpu);
        left = (int)(deadline - cpu->cycle);
    }
}
