#ifdef BUILD_ESP32
#include "esp_heap_caps.h"
#endif

typedef struct {
    u32 offset, low, high, id[2];
    u16 pos[3], last;
    u8 key[3][16];
} NeIndexEntry;
_Static_assert(sizeof(NeIndexEntry) == 76, "NE index record size");
typedef struct {
    NeIndexEntry entry;
    enum { NE_ROW_USABLE, NE_ROW_REJECTED } state : 8;
} NeIndexRow;
typedef struct {
    Candidate candidate;
    unsigned row;
} NeMatch;
enum { BART_CATALOG_LIMIT = 16384, NE_RESIDENCY_CYCLES = 33554432, NE_REPROBE_CYCLES = 65536 };

typedef struct {
    u32 base, cr3, limit, until, row;
    u16 selector;
    enum { NE_CACHE_EMPTY, NE_CACHE_MISS, NE_CACHE_HIT } state : 8;
} NeCached;
_Static_assert(sizeof(NeCached) == 24, "NE cache entry size");
static NeIndexRow *ne_index;
static unsigned ne_count;
static NeCached ne_cache[32];
static NeMatch ne_matches[2];
static struct {
    enum { NE_NEVER_LOADED, NE_LOADED } state;
    u32 cycle;
} ne_last_load;

static NeMatch *ne_free_match(void) {
    return bart_active == &ne_matches[0].candidate ? &ne_matches[1] : &ne_matches[0];
}

static void ne_reject_match(const Candidate *c) {
    for (unsigned i = 0; i < 2; i++)
        if (c == &ne_matches[i].candidate) ne_index[ne_matches[i].row].state = NE_ROW_REJECTED;
}

static int ne_compare(const NeIndexEntry *item, u32 offset, u32 low, u32 high) {
    if (item->offset != offset) return item->offset < offset ? -1 : 1;
    if (item->low != low) return item->low < low ? -1 : 1;
    if (item->high != high) return item->high < high ? -1 : 1;
    return 0;
}

static void *bart_resize(void *ptr, size_t bytes) {
#ifdef BUILD_ESP32
    return heap_caps_realloc(ptr, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return realloc(ptr, bytes);
#endif
}

static void bart_free(void *ptr) {
#ifdef BUILD_ESP32
    heap_caps_free(ptr);
#else
    free(ptr);
#endif
}

static int ne_compare_rows(const void *left, const void *right) {
    const NeIndexRow *l = left, *r = right;
    return ne_compare(&l->entry, r->entry.offset, r->entry.low, r->entry.high);
}

static bool ne_read_file(FILE *file) {
    u32 h[3];
    if (fread(h, 1, sizeof(h), file) != sizeof(h) || memcmp(h, "BNE1", 4) ||
        h[1] != sizeof(NeIndexEntry) || !h[2] || h[2] > BART_CATALOG_LIMIT - ne_count) return false;
    size_t bytes = h[2] * sizeof(NeIndexEntry);
    if (fseek(file, 0, SEEK_END) || ftell(file) != (long)(sizeof(h) + bytes) ||
        fseek(file, sizeof(h), SEEK_SET)) return false;
    NeIndexRow *rows = bart_resize(ne_index, (ne_count + h[2]) * sizeof(*rows));
    if (!rows) return false;
    ne_index = rows;
    for (unsigned i = 0; i < h[2]; i++) {
        NeIndexRow *row = &rows[ne_count + i];
        if (fread(&row->entry, sizeof(row->entry), 1, file) != 1) return false;
        row->state = NE_ROW_USABLE;
    }
    ne_count += h[2];
    return true;
}

static void ne_index_read(void) {
    bart_free(ne_index);
    ne_index = NULL;
    ne_count = 0;
    ne_last_load.state = NE_NEVER_LOADED;
    memset(ne_cache, 0, sizeof(ne_cache));
    DIR *dir = opendir(BART_DIR "/ne");
    if (!dir) return;
    for (struct dirent *e; (e = readdir(dir));) {
        size_t n = strlen(e->d_name);
        if (n <= 4 || n > 48 || strcasecmp(e->d_name + n - 4, ".idx")) continue;
        char path[80];
        snprintf(path, sizeof(path), BART_DIR "/ne/%s", e->d_name);
        FILE *file = fopen(path, "rb");
        if (file) {
            if (!ne_read_file(file)) printf("BART rejected %s\n", path);
            fclose(file);
        }
    }
    closedir(dir);
    if (ne_count) qsort(ne_index, ne_count, sizeof(*ne_index), ne_compare_rows);
    printf("BART NE catalog=%u\n", ne_count);
}

static bool ne_try_handoff(CPUI386 *cpu, unsigned i, u32 ip, const u8 *fetched, u32 n) {
    if (ne_index[i].state == NE_ROW_REJECTED) return false;
    const NeIndexEntry *r = &ne_index[i].entry;
    NeMatch *match = ne_free_match();
    Candidate *c = &match->candidate;
    BartHint *h = &c->hint;
    memset(h, 0, sizeof(*h));
    h->pos = 0x20000u + r->pos[0];
    h->count = 1;
    h->segs[0] = 0x2000;
    memcpy(h->key, r->key[0], sizeof(h->key));
    memcpy(h->segs + HINT_NE_ANCHORS, r->pos, sizeof(r->pos));
    memcpy(h->segs + HINT_NE_KEYS, r->key, sizeof(r->key));
    h->segs[HINT_NE_LAST] = r->last;
    h->segs[HINT_MODE] = BART_WIN16;
    if (!bart_ne_probe(cpu, h, ip, fetched, n)) return false;
    snprintf(c->path, sizeof(c->path), BART_DIR "/ne/b%08x%08x.bin", (unsigned)r->id[0], (unsigned)r->id[1]);
    c->state = BART_USABLE;
    match->row = i;
    bart_request_handoff(c);
    return true;
}

static bool ne_request_handoff(CPUI386 *cpu, u32 ip, const u8 *fetched, u32 n) {
    const struct I386Segment *cs = &cpu->seg[SEG_CS];
    if (!ne_count || !cpu->code16 || cpu->cpl != 3 || (cs->sel & 7) != 7 ||
        (cpu->cr0 & 0x80000001u) != 0x80000001u || (cpu->flags & 0x30100) ||
        (cs->flags & 0x40fc) != 0xf8 || cs->base > 0xffffffffu - cs->limit)
        return false;
    u32 cycle = (u32)cpu->cycle;
    if (ne_last_load.state == NE_LOADED && (u32)(cycle - ne_last_load.cycle) < NE_RESIDENCY_CYCLES) return false;
    NeCached *cache = &ne_cache[(cs->sel >> 3) % 32];
    if (cache->state != NE_CACHE_EMPTY && cache->selector == cs->sel && cache->base == cs->base &&
        cache->limit == cs->limit && cache->cr3 == cpu->cr3) {
        if (cache->state == NE_CACHE_HIT && ne_try_handoff(cpu, cache->row, ip, fetched, n)) return true;
        bool waiting = (s32)(cycle - cache->until) < 0;
        if (waiting) return false;
    }
    *cache = (NeCached){cs->base, cpu->cr3, cs->limit, cycle + NE_REPROBE_CYCLES, 0, cs->sel, NE_CACHE_MISS};
    static const u16 positions[] = {0, 16, 32, 64, 128, 256, 512, 1024, 2048};
    for (unsigned j = 0; j < sizeof(positions) / sizeof(*positions); j++) {
        unsigned offset = positions[j];
        if (offset + 7 > cs->limit) continue;
        const u8 *p = bart_ne_page(cpu, cs->base + offset, 8);
        if (!p) continue;
        u32 low, high;
        memcpy(&low, p, 4);
        memcpy(&high, p + 4, 4);
        unsigned lo = 0, hi = ne_count;
        while (lo < hi) {
            unsigned mid = lo + (hi - lo) / 2;
            if (ne_compare(&ne_index[mid].entry, offset, low, high) < 0) lo = mid + 1;
            else hi = mid;
        }
        for (unsigned i = lo; i < ne_count && !ne_compare(&ne_index[i].entry, offset, low, high); i++) {
            if (ne_try_handoff(cpu, i, ip, fetched, n)) {
                cache->state = NE_CACHE_HIT;
                cache->row = i;
                return true;
            }
        }
    }
    return false;
}
