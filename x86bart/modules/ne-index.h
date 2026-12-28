#ifdef BUILD_ESP32
#include "esp_heap_caps.h"
#endif

typedef struct {
    u32 offset, low, high, id[2];
    u16 pos[3], last;
    u8 key[3][16];
} NeIndexEntry;
_Static_assert(sizeof(NeIndexEntry) == 76, "NE index record size");
enum { BART_CATALOG_LIMIT = 16384, NE_RESIDENCY_CYCLES = 33554432, NE_REPROBE_CYCLES = 65536 };

typedef struct {
    u32 base, cr3, limit, until, row;
    u16 selector;
    bool valid;
} NeCached;
static NeIndexEntry *ne_index;
static unsigned ne_count;
static NeCached ne_cache[32];
static Candidate ne_matches[2];
static unsigned ne_selected;
static u32 ne_load_cycle;
static bool ne_loaded_once;
enum { NE_NO_ROW };

static Candidate *ne_free_match(void) {
    return &ne_matches[bart_active == &ne_matches[0]];
}

static bool ne_is_match(const Candidate *c) {
    return c == &ne_matches[0] || c == &ne_matches[1];
}

static bool ne_is_rejected(const NeIndexEntry *row) {
    return !row->id[0] && !row->id[1];
}

static void ne_reject_selected(void) {
    ne_index[ne_selected].id[0] = ne_index[ne_selected].id[1] = 0;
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
    const NeIndexEntry *r = right;
    return ne_compare(left, r->offset, r->low, r->high);
}

static bool ne_read_file(FILE *file) {
    u32 h[3];
    if (fread(h, 1, sizeof(h), file) != sizeof(h) || memcmp(h, "BNE1", 4) ||
        h[1] != sizeof(*ne_index) || !h[2] || h[2] > BART_CATALOG_LIMIT - ne_count) return false;
    size_t bytes = h[2] * sizeof(*ne_index);
    if (fseek(file, 0, SEEK_END) || ftell(file) != (long)(sizeof(h) + bytes) ||
        fseek(file, sizeof(h), SEEK_SET)) return false;
    NeIndexEntry *rows = bart_resize(ne_index, (ne_count + h[2]) * sizeof(*rows));
    if (!rows) return false;
    ne_index = rows;
    if (fread(rows + ne_count, 1, bytes, file) != bytes) return false;
    ne_count += h[2];
    return true;
}

static void ne_index_read(void) {
    bart_free(ne_index);
    ne_index = NULL;
    ne_count = 0;
    ne_loaded_once = false;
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
    const NeIndexEntry *r = &ne_index[i];
    Candidate *c = ne_free_match();
    BartHint *h = &c->hint;
    if (ne_is_rejected(r)) return false;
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
    c->disabled = false;
    ne_selected = i;
    handoff = c;
    return true;
}

static bool ne_request_handoff(CPUI386 *cpu, u32 ip, const u8 *fetched, u32 n) {
    const struct I386Segment *cs = &cpu->seg[SEG_CS];
    if (!ne_count || !cpu->code16 || cpu->cpl != 3 || (cs->sel & 7) != 7 ||
        (cpu->cr0 & 0x80000001u) != 0x80000001u || (cpu->flags & 0x30100) ||
        (cs->flags & 0x40fc) != 0xf8 || cs->base > 0xffffffffu - cs->limit)
        return false;
    u32 cycle = (u32)cpu->cycle;
    if (ne_loaded_once && (u32)(cycle - ne_load_cycle) < NE_RESIDENCY_CYCLES) return false;
    NeCached *cache = &ne_cache[(cs->sel >> 3) % 32];
    if (cache->valid && cache->selector == cs->sel && cache->base == cs->base &&
        cache->limit == cs->limit && cache->cr3 == cpu->cr3) {
        if (cache->row != NE_NO_ROW && ne_try_handoff(cpu, cache->row - 1, ip, fetched, n)) return true;
        bool waiting = (s32)(cycle - cache->until) < 0;
        if (waiting) return false;
    }
    *cache = (NeCached){cs->base, cpu->cr3, cs->limit, cycle + NE_REPROBE_CYCLES, NE_NO_ROW, cs->sel, true};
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
            if (ne_compare(&ne_index[mid], offset, low, high) < 0) lo = mid + 1;
            else hi = mid;
        }
        for (unsigned i = lo; i < ne_count && !ne_compare(&ne_index[i], offset, low, high); i++) {
            if (ne_try_handoff(cpu, i, ip, fetched, n)) {
                cache->row = i + 1;
                return true;
            }
        }
    }
    return false;
}
