#include "bartfile.h"

typedef enum { NE_UNBOUND, NE_CURRENT, NE_STALE, NE_DROPPED } NeBindingState;
typedef enum { NE_UNKNOWN, NE_FAILED, NE_PROVEN, NE_ACCESSED } NeProofState;
typedef enum { NE_UNTRACKED, NE_MARKED, NE_SUMMED, NE_WRITTEN } NePageState;
typedef struct NeFile {
    struct NeFile *next;
    char name[64];
    u8 *data;
    BartfileHeader head;
    const BartfileSegment *segment;
    const BartfileCover *cover;
    const BartfileSlot *slot;
    const BartfileFunction *function;
    u8 *bank;
    RvOp *ops;
    unsigned shift;
    struct NeBinding *place;
    unsigned long long retired;
} NeFile;
typedef struct NeBinding {
    u32 sel, base, limit, cr3, epoch;
    NeFile *file;
    u32 segment, *frame;
    struct NeProof *proof;
    unsigned gen;
    NeBindingState state;
} NeBinding;
typedef struct NeProof {
    u32 epoch;
    unsigned gen, fetched[2];
    NeProofState state;
    bool accessed[2];
} NeProof;
typedef struct {
    u32 ip, cr3, until;
} NeMiss;
typedef struct {
    u8 *at;
    u32 size, before, after;
} NeStore;
enum { NE_BINDINGS = 256, NE_PAGES = 4096, NE_CALLS = 0x50000000, NE_FLAT = 1024, NE_WAIT = 1 << 26, NE_BROKEN = AOT_FAULT + 1 };
enum { NE_SHIFT = 20, NE_FLAT_SEGMENT = 0xa0000 };
static NeMiss ne_miss[NE_FLAT];
static NeStore *ne_store;
static u32 ne_stores, ne_store_room;
static unsigned long long ne_checked, ne_mismatch;
static NeFile *ne_files;
static NeBinding ne_binding[NE_BINDINGS];
static u32 ne_epoch = 1, ne_writes, ne_page[NE_PAGES], ne_pages, ne_sum[NE_PAGES];
static u16 ne_slot[1 << 20];
static u8 ne_bits[NE_PAGES][512];
static NePageState ne_page_state[NE_PAGES];
static enum ne_mode ne_mode;
static bool ne_flat, ne_check;
static unsigned long long ne_bound, ne_unknown, ne_differs, ne_changed, ne_calls, ne_steps;
static u32 ne_state[8192];

static void ne_summary(void) {
    unsigned used = 0, files = 0;
    for (NeFile *f = ne_files; f; f = f->next, files++) used += f->retired != 0;
    fprintf(stderr, "NE files=%u used=%u bound=%llu unknown=%llu differs=%llu changed=%llu calls=%llu steps=%llu\n", files, used,
            ne_bound, ne_unknown, ne_differs, ne_changed, ne_calls, ne_steps);
    for (NeFile *f = ne_files; f; f = f->next)
        if (f->retired) fprintf(stderr, "%s %s %llu\n", f->head.flat32 ? "LE" : "NE", f->name, f->retired);
    FILE *sites = getenv("BART_RV_SITES") ? fopen(getenv("BART_RV_SITES"), "a") : NULL;
    for (NeFile *f = ne_files; sites && f; f = f->next)
        for (u32 k = 0; k < f->head.bank / 2; k++)
            if (f->ops[k].known) fprintf(sites, "%s %x\n", f->name, 2 * k);
    if (sites) fclose(sites);
}

static u32 ne_key(const NeFile *f, u32 segment, u32 offset) { return (segment + 1) << (f->head.flat32 ? NE_SHIFT : 16) | offset; }

static bool ne_load(const char *name) {
    FILE *in = fopen(name, "rb");
    BartfileHeader h;
    static const char built[BARTFILE_FIRMWARE_SIZE] = BART_FIRMWARE;
    if (!in) return false;
    bool ok = fread(&h, sizeof h, 1, in) == 1 && h.magic == BARTFILE_MAGIC && h.format == BARTFILE_FORMAT &&
              !memcmp(h.firmware, built, sizeof built) && h.address == BARTFILE_ADDRESS && h.nsegment && h.flat32 <= 1 && h.nsegment < (h.flat32 ? 0x1000 : 0x10000) &&
              h.nfunction && h.nfunction < 0x10000 && h.nslot >= 4 && !(h.nslot & (h.nslot - 1)) && h.bank >= 128 &&
              h.size < 64u << 20 && h.ncover < 1u << 24 && h.nslot < 1u << 24 &&
              h.size == sizeof h + h.nsegment * sizeof(BartfileSegment) + h.ncover * sizeof(BartfileCover) +
                            h.nslot * sizeof(BartfileSlot) + h.nfunction * sizeof(BartfileFunction) + h.bank;
    NeFile *f = ok ? calloc(1, sizeof *f) : NULL;
    u8 *data = f ? malloc(h.size) : NULL;
    ok = data && !fseek(in, 0, SEEK_SET) && fread(data, 1, h.size, in) == h.size && fgetc(in) == EOF &&
         bart_crc32(0, data + BARTFILE_CRC_START, h.size - BARTFILE_CRC_START) == h.crc;
    fclose(in);
    if (ok) {
        f->data = data;
        f->head = h;
        f->segment = (const BartfileSegment *)(data + sizeof h);
        f->cover = (const BartfileCover *)(f->segment + h.nsegment);
        f->slot = (const BartfileSlot *)(f->cover + h.ncover);
        f->function = (const BartfileFunction *)(f->slot + h.nslot);
        f->bank = (u8 *)(f->function + h.nfunction);
        f->shift = 32;
        for (u32 v = h.nslot; v > 1; v /= 2) f->shift--;
        for (u32 i = 0; ok && i < h.nsegment; i++) {
            const BartfileSegment *g = &f->segment[i];
            ok = g->size <= (h.flat32 ? NE_FLAT_SEGMENT : 0x10000) && g->cover <= h.ncover && g->ncover <= h.ncover - g->cover &&
                 g->function <= h.nfunction && g->nfunction <= h.nfunction - g->function;
            for (u32 k = 0; ok && k < g->ncover; k++)
                ok = f->cover[g->cover + k].offset <= f->cover[g->cover + k].last && f->cover[g->cover + k].last < g->size;
            for (const BartfileFunction *t = &f->function[g->function]; ok && t < &f->function[g->function + g->nfunction]; t++)
                ok = t->cover >= g->cover && t->cover - g->cover <= g->ncover && t->ncover <= g->ncover - (t->cover - g->cover);
        }
        bool empty = false;
        for (u32 i = 0; ok && i < h.nslot; i++) {
            if (!f->slot[i].key) {
                empty = true;
                continue;
            }
            const u32 segment = (f->slot[i].key >> (h.flat32 ? NE_SHIFT : 16)) - 1;
            ok = segment < h.nsegment && f->slot[i].function - f->segment[segment].function < f->segment[segment].nfunction;
        }
        ok &= empty;
        for (u32 i = 0; ok && i < h.nfunction; i++)
            ok = !(f->function[i].address & 1) && f->function[i].address - BARTFILE_ADDRESS <= h.bank - 4 &&
                 f->function[i].cover <= h.ncover && f->function[i].ncover <= h.ncover - f->function[i].cover;
        f->ops = ok ? calloc(h.bank / 2 + 1, sizeof *f->ops) : NULL;
        f->place = ok && h.flat32 ? calloc(h.nsegment, sizeof *f->place) : NULL;
        ok = f->ops && (f->place || !h.flat32);
    }
    if (!ok) {
        free(data);
        free(f);
        printf("BART rejected %s\n", name);
        return false;
    }
    for (u32 i = 0; i < BARTFILE_ABI_SLOTS; i++) {
        const u32 to = NE_CALLS + 4 * i;
        memcpy(f->bank + BARTFILE_ABI_OFFSET + 4 * i, &to, 4);
    }
    snprintf(f->name, sizeof f->name, "%s", name);
    ne_flat |= h.flat32;
    f->next = ne_files;
    ne_files = f;
    return true;
}

static void ne_scan(void) {
    ne_mode = NE_OFF;
    ne_check = getenv("BART_CHECK") != NULL;
    DIR *d = opendir(BART_DIR);
    struct dirent *e;
    char path[160];
    while (d && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n > 5 && !strcmp(e->d_name + n - 5, ".bart") &&
            snprintf(path, sizeof path, "%s/%s", BART_DIR, e->d_name) < (int)sizeof path && ne_load(path))
            ne_mode = NE_ON;
    }
    if (d) closedir(d);
    if (ne_mode == NE_ON) atexit(ne_summary);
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
        bart_code_page[page] = BART_PAGE_UNWATCHED;
        ne_slot[page] = 0;
        memset(ne_bits[i], 0, sizeof ne_bits[i]);
        ne_page_state[i] = NE_UNTRACKED;
    }
    ne_pages = 0;
}

static bool ne_take_writes(CPUI386 *cpu) {
    u32 n = bart_code_writes - ne_writes;
    bool changed = n > BART_CODE_QUEUE;
    for (u32 i = 0; i < n && i < BART_CODE_QUEUE; i++) {
        u32 page = bart_code_written[(ne_writes + i) & (BART_CODE_QUEUE - 1)], slot = ne_slot[page];
        bart_code_page[page] = BART_PAGE_CLEAN;
        if (slot && ne_page_sum(cpu, slot - 1) != ne_sum[slot - 1]) ne_page_state[slot - 1] = NE_WRITTEN;
        if (!slot || ne_page_state[slot - 1] == NE_WRITTEN) changed = true;
    }
    ne_writes = bart_code_writes;
    return changed;
}

static const u8 *ne_at(CPUI386 *cpu, u32 lin, u32 n) { return cpu->cpl ? bart_ne_page(cpu, lin, n) : le_page(cpu, lin, n); }

static bool ne_mark_page(u32 page, u32 first, u32 n) {
    if (!ne_slot[page]) {
        if (ne_pages == NE_PAGES) return false;
        bart_code_page[page] = BART_PAGE_CLEAN;
        ne_page[ne_pages++] = page;
        ne_slot[page] = (u16)ne_pages;
    }
    u32 slot = ne_slot[page] - 1;
    for (u32 i = first; i < first + n; i++) ne_bits[slot][i >> 3] |= 1u << (i & 7);
    ne_page_state[slot] = NE_MARKED;
    return true;
}

static const u8 *ne_cover_piece(CPUI386 *cpu, const BartfileCover *c, u32 base, u32 at, u32 *n) {
    const u32 lin = base + at;
    *n = 4096 - (lin & 4095);
    if (*n > c->last - at + 1u) *n = c->last - at + 1u;
    return ne_at(cpu, lin, *n);
}

static bool ne_cover_matches(CPUI386 *cpu, const BartfileCover *cover, u32 ncover, u32 want, u32 base) {
    u32 crc = 0, n;
    for (const BartfileCover *c = cover; c < cover + ncover; c++)
        for (u32 at = c->offset; at <= c->last; at += n) {
            const u8 *p = ne_cover_piece(cpu, c, base, at, &n);
            if (!p) return false;
            crc = bart_crc32(crc, p, n);
        }
    return crc == want;
}

static bool ne_watch_cover(CPUI386 *cpu, const BartfileCover *cover, u32 ncover, u32 base) {
    u32 n;
    for (const BartfileCover *c = cover; c < cover + ncover; c++)
        for (u32 at = c->offset; at <= c->last; at += n) {
            const u8 *p = ne_cover_piece(cpu, c, base, at, &n);
            if (!p || !ne_mark_page((u32)(p - cpu->phys_mem) >> 12, (u32)(p - cpu->phys_mem) & 4095, n)) return false;
        }
    return true;
}

static bool ne_sample(CPUI386 *cpu, const BartfileCover *c, u32 ncover, u32 want, u32 base) {
    u32 crc = 0, left = BARTFILE_PROBE_BYTES;
    for (u32 k = 0; k < ncover && left; k++)
        for (u32 at = c[k].offset; at <= c[k].last && left;) {
            u32 n = 4096 - ((base + at) & 4095);
            if (n > c[k].last - at + 1u) n = c[k].last - at + 1u;
            if (n > left) n = left;
            const u8 *p = ne_at(cpu, base + at, n);
            if (!p) return false;
            crc = bart_crc32(crc, p, n);
            at += n;
            left -= n;
        }
    return crc == want;
}

static bool ne_probe(CPUI386 *cpu, const NeFile *f, u32 segment, u32 base, u32 limit) {
    const BartfileSegment *g = &f->segment[segment];
    const BartfileCover *cover = &f->cover[g->cover];
    if (!g->ncover || g->size - 1 > limit || !ne_sample(cpu, cover, g->ncover, g->probe, base)) return false;
    if (ne_cover_matches(cpu, cover, g->ncover, g->crc, base)) return true;
    ne_differs++;
    return false;
}

static void ne_update_sums(CPUI386 *cpu) {
    for (u32 i = 0; i < ne_pages; i++)
        if (ne_page_state[i] == NE_MARKED) {
            ne_sum[i] = ne_page_sum(cpu, i);
            ne_page_state[i] = NE_SUMMED;
        }
}

static void ne_refresh(CPUI386 *cpu) {
    if (ne_writes != bart_code_writes && ne_take_writes(cpu)) {
        ne_epoch++;
        ne_changed++;
        ne_forget();
    }
}

static u32 ne_frame(CPUI386 *cpu, u32 page) {
    const u8 *p = le_page(cpu, page << 12, 1);
    return p ? (u32)(p - cpu->phys_mem) >> 12 : 0;
}

static bool ne_flat_mostly_matches(CPUI386 *cpu, const NeFile *f, u32 segment, u32 base) {
    const BartfileSegment *g = &f->segment[segment];
    u32 same = 0, all = 0;
    for (const BartfileFunction *t = &f->function[g->function]; t < &f->function[g->function + g->nfunction]; t++) {
        u32 bytes = 0;
        for (u32 k = 0; k < t->ncover; k++) bytes += f->cover[t->cover + k].last - f->cover[t->cover + k].offset + 1u;
        all += bytes;
        if (ne_cover_matches(cpu, &f->cover[t->cover], t->ncover, t->crc, base)) same += bytes;
    }
    return 2 * same > all;
}

static NeBindingState ne_binding_state(const NeBinding *b) {
    if (b->state != NE_CURRENT) return b->state;
    return b->epoch == ne_epoch && (!b->file->head.flat32 || b->gen == tlb_gen) ? NE_CURRENT : NE_STALE;
}

static bool ne_flat_sync(CPUI386 *cpu, NeBinding *b) {
    if (ne_binding_state(b) == NE_CURRENT) return true;
    const u32 pages = b->file->segment[b->segment].size / 4096 + 2;
    bool same = b->epoch == ne_epoch;
    for (u32 i = 0; same && i < pages; i++) same = !b->frame[i] || b->frame[i] == ne_frame(cpu, (b->base >> 12) + i);
    b->epoch = ne_epoch;
    b->gen = tlb_gen;
    if (same) return true;
    memset(b->frame, 0, pages * sizeof *b->frame);
    memset(b->proof, 0, b->file->segment[b->segment].nfunction * sizeof *b->proof);
    if (ne_flat_mostly_matches(cpu, b->file, b->segment, b->base)) return true;
    b->file = NULL;
    b->state = NE_DROPPED;
    return false;
}

static NeProofState ne_proof_state(const NeProof *proof, bool user) {
    if (proof->epoch != ne_epoch || (proof->state == NE_FAILED && proof->gen != tlb_gen)) return NE_UNKNOWN;
    return proof->state == NE_PROVEN && proof->accessed[user] && proof->fetched[user] == tlb_gen ? NE_ACCESSED : proof->state;
}

static bool ne_flat_proven(CPUI386 *cpu, NeBinding *b, u32 function) {
    const NeFile *f = b->file;
    const BartfileFunction *t = &f->function[function];
    NeProof *proof = &b->proof[function - f->segment[b->segment].function];
    const NeProofState state = ne_proof_state(proof, cpu->cpl == 3);
    if (state != NE_UNKNOWN) return state != NE_FAILED;
    *proof = (NeProof){ .epoch = ne_epoch, .gen = tlb_gen, .state = NE_FAILED };
    if (!ne_cover_matches(cpu, &f->cover[t->cover], t->ncover, t->crc, b->base) ||
        !ne_watch_cover(cpu, &f->cover[t->cover], t->ncover, b->base)) {
        ne_differs++;
        return false;
    }
    for (u32 k = 0; k < t->ncover; k++)
        for (u32 page = (b->base + f->cover[t->cover + k].offset) >> 12; page <= (b->base + f->cover[t->cover + k].last) >> 12; page++)
            b->frame[page - (b->base >> 12)] = ne_frame(cpu, page);
    ne_update_sums(cpu);
    bart_code_watch = true;
    ftlb_flush(cpu);
    proof->state = NE_PROVEN;
    return true;
}

static const BartfileSlot *ne_entry(const NeFile *f, u32 key) {
    for (u32 h = (key * BARTFILE_HASH_MULTIPLIER) >> f->shift;; h = (h + 1) & (f->head.nslot - 1)) {
        if (f->slot[h].key == key) return &f->slot[h];
        if (!f->slot[h].key) return NULL;
    }
}

static NeBinding *ne_flat_search(CPUI386 *cpu, u32 ip) {
    for (NeFile *f = ne_files; f; f = f->next)
        for (const BartfileSlot *e = f->slot; f->place && e < f->slot + f->head.nslot; e++) {
            u32 segment = (e->key >> NE_SHIFT) - 1, base = ip - (e->key & ((1u << NE_SHIFT) - 1));
            if (!e->key || base & 3 || base > ip || f->place[segment].state == NE_CURRENT) continue;
            const BartfileFunction *t = &f->function[e->function];
            const BartfileCover *cover = &f->cover[t->cover];
            if (!t->ncover || !ne_sample(cpu, cover, t->ncover, t->probe, base) || !ne_flat_mostly_matches(cpu, f, segment, base)) continue;
            NeBinding *b = &f->place[segment];
            if (!b->frame) b->frame = calloc(f->segment[segment].size / 4096 + 2, sizeof *b->frame);
            if (!b->proof) b->proof = calloc(f->segment[segment].nfunction, sizeof *b->proof);
            if (!b->frame || !b->proof) abort();
            memset(b->frame, 0, (f->segment[segment].size / 4096 + 2) * sizeof *b->frame);
            memset(b->proof, 0, f->segment[segment].nfunction * sizeof *b->proof);
            *b = (NeBinding){ .base = base, .file = f, .segment = segment, .frame = b->frame, .proof = b->proof, .gen = tlb_gen, .epoch = ne_epoch, .state = NE_CURRENT };
            ne_bound++;
            return b;
        }
    return NULL;
}

static bool ne_flat_holds(const NeBinding *b, u32 ip) { return b && b->state == NE_CURRENT && ip - b->base < b->file->segment[b->segment].size; }

static NeBinding *ne_flat_bind(CPUI386 *cpu) {
    static NeBinding *last;
    u32 ip = cpu->next_ip;
    ne_refresh(cpu);
    NeBinding *b = ne_flat_holds(last, ip) && ne_flat_sync(cpu, last) ? last : NULL;
    for (NeFile *f = ne_files; f && !b; f = f->next)
        for (u32 i = 0; f->place && i < f->head.nsegment && !b; i++)
            if (ne_flat_holds(&f->place[i], ip) && ne_flat_sync(cpu, &f->place[i])) b = &f->place[i];
    if (!b) {
        NeMiss *miss = &ne_miss[(ip ^ ip >> 10) & (NE_FLAT - 1)];
        if (search_state(cpu, miss->ip == ip && miss->cr3 == cpu->cr3, miss->until) == SEARCH_WAITING) return NULL;
        b = ne_flat_search(cpu, ip);
        if (!b) {
            *miss = (NeMiss){ ip, cpu->cr3, (u32)cpu->cycle + NE_WAIT };
            ne_unknown++;
            return NULL;
        }
    }
    return last = b;
}

static NeBinding *ne_bind(CPUI386 *cpu) {
    const struct I386Segment *cs = &cpu->seg[SEG_CS];
    NeBinding *b = &ne_binding[(cs->sel >> 3) & (NE_BINDINGS - 1)];
    ne_refresh(cpu);
    bool same = b->sel == cs->sel && b->base == cs->base && b->limit == cs->limit && b->cr3 == cpu->cr3;
    const NeBindingState state = same ? ne_binding_state(b) : NE_UNBOUND;
    if (state == NE_CURRENT) return b;
    if (state == NE_DROPPED) return NULL;
    NeFile *file = state == NE_STALE ? b->file : NULL;
    u32 segment = b->segment;
    if (!file || !ne_probe(cpu, file, segment, cs->base, cs->limit)) {
        file = NULL;
        for (NeFile *f = ne_files; f && !file; f = f->next)
            for (segment = 0; !f->head.flat32 && segment < f->head.nsegment; segment++)
                if (ne_probe(cpu, f, segment, cs->base, cs->limit)) {
                    file = f;
                    break;
                }
    }
    if (file && !ne_watch_cover(cpu, &file->cover[file->segment[segment].cover], file->segment[segment].ncover, cs->base)) file = NULL;
    ne_update_sums(cpu);
    *b = (NeBinding){ .sel = cs->sel, .base = cs->base, .limit = cs->limit, .cr3 = cpu->cr3, .epoch = ne_epoch, .file = file, .segment = segment, .state = file ? NE_CURRENT : NE_DROPPED };
    if (file) {
        bart_code_watch = true;
        ftlb_flush(cpu);
        ne_bound++;
    } else ne_unknown++;
    return file ? b : NULL;
}

static bool ne_flat_user(CPUI386 *cpu) {
    const struct I386Segment *cs = &cpu->seg[SEG_CS];
    return cpu->cr0 & 0x80000000u && cpu->cpl == 3 && (cs->flags & 0x40fc) == 0x40f8 && !cs->base && cs->limit == 0xffffffffu;
}

static inline NeBinding *ne_find_or_bind(CPUI386 *cpu) {
    if (ne_mode == NE_UNSCANNED) ne_scan();
    if (ne_mode != NE_ON || !(cpu->cr0 & 1) || (cpu->flags & (VM | TF | 0x10000))) return NULL;
    if (cpu->code16) return cpu->cr0 & 0x80000000u && cpu->cpl == 3 && cpu->sp_mask == 0xffff ? ne_bind(cpu) : NULL;
    return ne_flat && cpu->sp_mask == 0xffffffffu && (le_flat_kernel(cpu) || ne_flat_user(cpu)) ? ne_flat_bind(cpu) : NULL;
}

static inline bool ne_owns(CPUI386 *cpu) { return ne_find_or_bind(cpu) != NULL; }

static bool ne_accessed(CPUI386 *cpu, u32 page) {
    if (ftlb[page & (FTLB_N - 1)].rtag == page) return true;
    if (!ne_at(cpu, page << 12, 1)) return false;
    if (!(cpu->cr0 & 0x80000000u)) return true;
    const u32 pde = le_word(cpu->phys_mem + (cpu->cr3 & ~4095u) + (page >> 10) * 4);
    return pde & le_word(cpu->phys_mem + (pde & ~4095u) + (page & 1023) * 4) & 0x20;
}

static bool ne_pages_accessed(CPUI386 *cpu, const NeBinding *b, u32 function, u32 ip) {
    const NeFile *f = b->file;
    const BartfileFunction *t = &f->function[function];
    NeProof *proof = f->head.flat32 ? &b->proof[function - f->segment[b->segment].function] : NULL;
    const bool user = cpu->cpl == 3;
    if (proof && ne_proof_state(proof, user) == NE_ACCESSED) return true;
    const u32 at = cpu->seg[SEG_CS].base + ip;
    if (ftlb[at >> 12 & (FTLB_N - 1)].rtag != at >> 12) aot_fast_page(cpu, at, 1, 0);
    for (const BartfileCover *c = &f->cover[t->cover]; c < &f->cover[t->cover + t->ncover]; c++)
        for (u32 page = (b->base + c->offset) >> 12; page <= (b->base + c->last) >> 12; page++)
            if (!ne_accessed(cpu, page)) return false;
    if (proof) {
        proof->accessed[user] = true;
        proof->fetched[user] = tlb_gen;
    }
    return true;
}

static const BartfileSlot *ne_lookup(CPUI386 *cpu, NeBinding *b, u32 ip) {
    const bool flat = b->file->head.flat32;
    u32 at = flat ? ip - b->base : ip;
    if (at >= (flat ? b->file->segment[b->segment].size : 0x10000)) return NULL;
    const BartfileSlot *e = ne_entry(b->file, ne_key(b->file, b->segment, at));
    return !e || (flat && !ne_flat_proven(cpu, b, e->function)) || !ne_pages_accessed(cpu, b, e->function, ip) ? NULL : e;
}

static void ne_note(AotState *s, u32 at, u32 size) {
    u8 *p = aot_fast_page(s->cpu, at, size, 1);
    if (!p) return;
    if (ne_stores == ne_store_room) {
        ne_store_room = ne_store_room ? 2 * ne_store_room : 1024;
        ne_store = realloc(ne_store, ne_store_room * sizeof *ne_store);
        if (!ne_store) abort();
    }
    NeStore *e = &ne_store[ne_stores++];
    *e = (NeStore){ p, size };
    memcpy(&e->before, p, size);
}

static bool ne_patches(AotState *s, u32 at, u32 size) {
    const u8 *p = bart_code_watch ? aot_fast_page(s->cpu, at, size, 1) : NULL;
    const size_t first = (size_t)(p - s->mem);
    const u32 slot = p && first < (size_t)((CPUI386 *)s->cpu)->phys_mem_size ? ne_slot[first >> 12] : 0;
    for (u32 i = first & 4095; slot && i < (first & 4095) + size; i++)
        if (ne_bits[slot - 1][i >> 3] >> (i & 7) & 1) return true;
    return false;
}

static bool ne_abi(BartRv *m, u32 pc) {
    AotState *s = m->context;
    u32 *a = m->x + 11, n = (pc - NE_CALLS) / 4, r = 0;
    const bool store = n >= 8 && n <= 10;
    if (ne_check && store) ne_note(s, a[0], 1u << (n - 8));
    if (store && ne_patches(s, a[0], 1u << (n - 8))) s->fault = 1;
    else switch (pc - NE_CALLS < 4 * BARTFILE_ABI_SLOTS ? n : BARTFILE_ABI_SLOTS) {
    case 2: r = aot_ld8(s, a[0]); break;
    case 3: r = aot_ld16(s, a[0]); break;
    case 4: r = aot_ld32(s, a[0]); break;
    case 5: r = aot_load_for_update8(s, a[0]); break;
    case 6: r = aot_load_for_update16(s, a[0]); break;
    case 7: r = aot_load_for_update32(s, a[0]); break;
    case 8: aot_st8(s, a[0], a[1]); break;
    case 9: aot_st16(s, a[0], a[1]); break;
    case 10: aot_st32(s, a[0], a[1]); break;
    default: return false;
    }
    ne_state[148 / 4] = s->fault;
    m->x[10] = r;
    return true;
}

static u32 ne_call(const NeBinding *b, AotState *s, u32 function, u32 label) {
    NeFile *f = b->file;
    const u32 rs = s->rs;
    BartRv m = {
        .payload = f->bank, .size = f->head.bank, .ops = f->ops, .areas = 1,
        .area = {{RV_RAM, sizeof ne_state, (u8 *)ne_state, true}},
        .context = s, .call = ne_abi, .allow_misaligned = true,
    };
    memcpy(ne_state, s, 124);
    if (f->head.flat32) ne_state[offsetof(AotState, rs) / 4] = b->base;
    ne_state[132 / 4] = s->flags_mask;
    ne_state[144 / 4] = s->vm;
    ne_state[148 / 4] = 0;
    ne_state[156 / 4] = ne_state[160 / 4] = 0;
    memcpy(ne_state + 168 / 4, s->ok, sizeof s->ok);
    m.x[1] = RV_END;
    m.x[2] = RV_RAM + sizeof ne_state;
    m.x[10] = RV_RAM;
    m.x[11] = label;
    if (!bart_rv_run(&m, f->function[function].address, ne_check ? 1 << 24 : 0x7fffffff) || m.x[10] > AOT_FAULT) {
        if (ne_check) return NE_BROKEN;
        printf("BART %s failed at %04x:%04x pc=%x\n", f->name, s->sel[1], s->eip, m.pc);
        exit(EXIT_FAILURE);
    }
    memcpy(s, ne_state, 124);
    s->rs = rs;
    return m.x[10];
}

static u32 ne_undefined(const u8 *p, u32 cl, u32 last, u32 undefined) {
    enum { ALL = OF | SF | ZF | AF | PF | CF };
    bool word = false;
    while (*p == 0x66 || *p == 0x67 || (*p & 0xe7) == 0x26 || (*p >= 0x64 && *p <= 0x65) || *p == 0xf0 || *p >= 0xf2 && *p <= 0xf3) word |= *p++ == 0x66;
    const u8 op = p[0], m = p[1], group = m >> 3 & 7;
    if ((op < 0x40 && (op & 7) < 6) || (op >= 0x80 && op <= 0x83)) {
        const u8 kind = op < 0x40 ? op >> 3 : group;
        return kind == 1 || kind == 4 || kind == 6 ? AF : 0;
    }
    if (op == 0x84 || op == 0x85 || op == 0xa8 || op == 0xa9) return AF;
    if ((op >= 0x40 && op < 0x50) || ((op == 0xfe || op == 0xff) && group < 2)) return undefined & CF;
    if (op == 0x69 || op == 0x6b || (op == 0x0f && m == 0xaf)) return SF | ZF | AF | PF;
    const bool twice = op == 0x0f && (m == 0xa4 || m == 0xa5 || m == 0xac || m == 0xad);
    if (twice || op == 0xc0 || op == 0xc1 || (op >= 0xd0 && op <= 0xd3)) {
        const u32 bits = twice || op & 1 ? word ? 16 : 32 : 8;
        const u32 count = (twice ? m & 1 : op >= 0xd2) ? cl & 31 : op >= 0xd0 && !twice ? 1 : last & 31;
        if (!count) return undefined;
        if (!twice && group < 4) return (undefined & ~(OF | CF)) | (count > 1 ? OF : 0);
        return AF | (count > 1 ? OF : 0) | (count >= bits ? CF : 0) | (twice && count > bits ? ALL : 0);
    }
    if (op == 0xf6 || op == 0xf7) return group < 2 ? AF : group == 2 ? undefined : group == 3 ? 0 : group < 6 ? SF | ZF | AF | PF : ALL;
    if (op == 0x0f && (m == 0xa3 || m == 0xab || m == 0xb3 || m == 0xba || m == 0xbb)) return (undefined & ZF) | OF | SF | AF | PF;
    if (op == 0x0f && (m == 0xbc || m == 0xbd)) return ALL & ~ZF;
    if (op == 0x0f && (m == 0xb0 || m == 0xb1 || m == 0xc0 || m == 0xc1)) return 0;
    if (op == 0x27 || op == 0x2f) return OF;
    if (op == 0x37 || op == 0x3f) return OF | SF | ZF | PF;
    if (op == 0xd4 || op == 0xd5) return OF | AF | CF;
    if (op == 0xf5 || op == 0xf8 || op == 0xf9) return op == 0xf5 ? undefined : undefined & ~CF;
    if (op == 0x9e) return undefined & OF;
    return op == 0xa6 || op == 0xa7 || op == 0xae || op == 0xaf ? 0 : undefined;
}

typedef enum { NE_RECORD, NE_ROLL_BACK, NE_INTERPRET, NE_COMPARE, NE_VERIFIED } NeVerifyStep;

static bool ne_verify(CPUI386 *cpu, const NeBinding *b, const AotState *s, u32 ret, int steps) {
    const u32 ip = cpu->next_ip;
    const unsigned long cycle = cpu->cycle;
    const bool broken = ret == NE_BROKEN;
    bool ok = true, same;
    u32 undefined = 0, flags;
    for (NeVerifyStep step = NE_RECORD; step != NE_VERIFIED;) switch (step) {
    case NE_RECORD:
        for (u32 i = 0; i < ne_stores; i++) memcpy(&ne_store[i].after, ne_store[i].at, ne_store[i].size);
        step = NE_ROLL_BACK;
        break;
    case NE_ROLL_BACK:
        for (u32 i = ne_stores; i--;) memcpy(ne_store[i].at, &ne_store[i].before, ne_store[i].size);
        step = NE_INTERPRET;
        break;
    case NE_INTERPRET:
        ne_mode = NE_PAUSED;
        for (int i = 0; ok && !broken && i < steps; i++) {
            const u8 *code = ne_at(cpu, cpu->seg[SEG_CS].base + cpu->next_ip, 1);
            const u32 cl = cpu->gprx[1].r32, at = cpu->next_ip;
            cpu->ifetch.paddr = 0;
            ok = aot_interpret(cpu, 1);
            if (code) undefined = ne_undefined(code, cl, code[cpu->next_ip - at - 1 & 15], undefined);
        }
        ne_mode = NE_ON;
        cpu->ifetch.paddr = 0;
        ftlb_check(cpu);
        refresh_flags(cpu);
        cpu->cc.mask = 0;
        step = NE_COMPARE;
        break;
    case NE_COMPARE:
        flags = s->eflags | aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | (s->df & 0x400);
        same = ok && !broken && cpu->cycle - cycle == (unsigned long)steps && cpu->next_ip == s->eip && !((cpu->flags ^ flags) & ~undefined);
        for (int i = 0; same && i < 8; i++) same = cpu->gprx[i].r32 == s->r[i];
        for (u32 i = 0; same && i < ne_stores; i++) same = !memcmp(ne_store[i].at, &ne_store[i].after, ne_store[i].size);
        if (steps > 0) ne_checked += steps;
        if (!same && ne_mismatch++ < 40) {
            fprintf(stderr, "BART mismatch %s segment %u+%x steps=%d ret=%u ok=%d cycles=%ld ip=%x/%x flags=%x/%x undefined=%x", b->file->name,
                    b->segment + 1, b->file->head.flat32 ? ip - b->base : ip, steps, ret, ok, (long)(cpu->cycle - cycle), cpu->next_ip, s->eip, cpu->flags, flags, undefined);
            for (int i = 0; i < 8; i++)
                if (cpu->gprx[i].r32 != s->r[i]) fprintf(stderr, " r%d=%x/%x", i, cpu->gprx[i].r32, s->r[i]);
            for (u32 i = 0; i < ne_stores; i++)
                if (memcmp(ne_store[i].at, &ne_store[i].after, ne_store[i].size))
                    fprintf(stderr, " [%x]=%x/%x:%u", (u32)(ne_store[i].at - cpu->phys_mem), le_word(ne_store[i].at), ne_store[i].after, ne_store[i].size);
            fputc('\n', stderr);
        }
        step = NE_VERIFIED;
        break;
    case NE_VERIFIED:
        break;
    }
    return ok;
}

typedef enum { NE_BIND, NE_NATIVE, NE_CHAIN, NE_VERIFY, NE_COMMIT, NE_SINGLE_STEP } NeRunState;

static u32 ne_leave_native(AotState *s, u32 ret) {
    aot_paged = false;
    if (ret != AOT_FAULT) return ret;
    s->steps++;
    return AOT_INTERP;
}

static int ne_exec(CPUI386 *cpu, int stepcount) {
    AotState *s = &aot_s;
    unsigned long deadline = (unsigned long)cpu->cycle + stepcount;
    int left = stepcount;
    NeBinding *b = NULL;
    const BartfileSlot *e = NULL;
    u32 ret = AOT_INTERP, function = 0, label = 0;
    bool ok;
    ftlb_check(cpu);
    for (NeRunState run = NE_BIND;;) switch (run) {
    case NE_BIND:
        b = cpu->stop || fast_rescheduled || (cpu->intr && (cpu->flags & IF)) || left <= 0 ? NULL : ne_find_or_bind(cpu);
        if (!b) return 1;
        e = ne_lookup(cpu, b, cpu->next_ip);
        run = NE_SINGLE_STEP;
        if (!e) break;
        aot_import(cpu);
        aot_paged = true;
        for (int i = 0; i < 6; i++)
            for (int k = 0; k < 6; k++) s->ok[i][k / 3][k % 3] = cpu->seg[i].ok[k / 3][k % 3];
        s->steps = left;
        function = e->function;
        label = e->label;
        run = NE_NATIVE;
        break;
    case NE_NATIVE:
        ne_calls++;
        ne_stores = 0;
        ret = ne_call(b, s, function, label);
        run = ne_check ? NE_VERIFY : s->steps <= 0 || ret >= AOT_INTERP || ne_writes != bart_code_writes ? NE_COMMIT : NE_CHAIN;
        break;
    case NE_CHAIN:
        run = NE_COMMIT;
        if (ret == AOT_CHAIN) {
            function = s->next >> 16;
            label = s->next & 0xffff;
            if (function < b->file->head.nfunction && (!b->file->head.flat32 || ne_flat_proven(cpu, b, function)) &&
                ne_pages_accessed(cpu, b, function, s->eip)) run = NE_NATIVE;
        } else if ((e = ne_lookup(cpu, b, s->eip))) {
            function = e->function;
            label = e->label;
            run = NE_NATIVE;
        }
        break;
    case NE_VERIFY:
        ret = ne_leave_native(s, ret);
        if (!ne_verify(cpu, b, s, ret, left - s->steps)) return 0;
        left = (int)(deadline - cpu->cycle);
        run = ret < AOT_INTERP || left <= 0 ? NE_BIND : NE_SINGLE_STEP;
        break;
    case NE_COMMIT:
        ret = ne_leave_native(s, ret);
        aot_export(cpu);
        insns_native += (u32)(left - s->steps);
        b->file->retired += (u32)(left - s->steps);
        cpu->cycle = deadline - s->steps;
        left = s->steps;
        cpu->ifetch.paddr = 0;
        ftlb_check(cpu);
        run = ret != AOT_INTERP || left <= 0 ? NE_BIND : NE_SINGLE_STEP;
        break;
    case NE_SINGLE_STEP:
        ne_steps++;
        ne_mode = NE_PAUSED;
        cpu->ifetch.paddr = 0;
        ok = aot_interpret(cpu, 1);
        cpu->ifetch.paddr = 0;
        ne_mode = NE_ON;
        if (!ok) return 0;
        ftlb_check(cpu);
        left = (int)(deadline - cpu->cycle);
        run = NE_BIND;
        break;
    }
}

static unsigned long long ne_retired(void) {
    unsigned long long retired = 0;
    for (const NeFile *f = ne_files; f; f = f->next) retired += f->retired;
    return retired;
}
