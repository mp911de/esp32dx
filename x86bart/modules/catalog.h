#ifdef BUILD_ESP32
_Static_assert(sizeof(Bart) == 256, "ABI");
static bool bart_contains(const void *p, size_t n, size_t bytes) {
    return n <= bytes && (uintptr_t)p - 0x4a000000u <= bytes - n;
}
int bart_bind(void *payload, size_t bytes) {
    Bart *m = payload;
    const void *services[] = {
#include "services.h"
    };
    if (bytes < sizeof(*m) || bytes > 0x300000 || m->magic != 0x54524142 ||
        m->abi != 1 || bytes != m->bytes || m->functions > MAX_FUNCTIONS ||
        m->signature >= m->functions || m->lo >= m->hi || m->hi > 0xa0000 ||
        m->shift < 14 || m->shift > 30 || (1u << (32 - m->shift)) != m->slots ||
        !bart_contains(m->hash, m->slots * sizeof(AotEntry), bytes) ||
        !bart_contains(m->fn, m->functions * sizeof(AotFn *), bytes) ||
        !bart_contains(m->range, m->functions * sizeof(AotRange), bytes) ||
        !bart_contains(m->segs, m->functions * sizeof(u16), bytes) ||
        !bart_contains(m->reloc, sizeof(u32), bytes) ||
        !bart_contains(m->image, m->hi - m->lo, bytes))
        return -1;
    memcpy(m->services, services, sizeof(services));
    return 0;
}
#elif defined(BART_LINKED)
static void *bart_load(const char *path, size_t *bytes) {
    static Bart m = {.generation = 1};
    return path ? &m : NULL;
}
#else
static void *bart_load(const char *path, size_t *bytes) {
    static Bart m;
    static void *handle;
    if (handle) {
        dlclose(handle);
        handle = NULL;
    }
    if (!path)
        return NULL;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 80, SEEK_SET);
    size_t n = fread(&m, 1, 36, f);
    fclose(f);
    if (n != 36 || m.magic != 0x54524142 || m.abi != 1)
        return NULL;
    char p[160];
    snprintf(p, sizeof p, "%s.dylib", path);
    handle = dlopen(p, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        fprintf(stderr, "BART dlopen %s\n", dlerror());
        return NULL;
    }
#define BART_SYMBOL(k)                                                         \
    m.k = dlsym(handle, "aot_" #k);                                            \
    if (!m.k)                                                                  \
    return NULL
    BART_SYMBOL(hash);
    BART_SYMBOL(fn);
    BART_SYMBOL(range);
    BART_SYMBOL(segs);
    BART_SYMBOL(reloc);
    BART_SYMBOL(image);
    return &m;
}
#endif
typedef struct {
    BartHint hint;
    char path[64];
    bool disabled;
    unsigned retries;
} Candidate;
static Candidate candidates[6];
static unsigned ncandidates;
static void bart_drop(void) {
    if (bart) {
        printf("BART unload generation=%u calls=%u\n",
               (unsigned)bart->generation, (unsigned)bart_calls);
        size_t bytes = 0;
        bart = NULL;
        bart_load(NULL, &bytes);
    }
    bart_watch_lo = bart_watch_hi = 0;
    aot_on = false;
    detect_init = skip_init = false;
    aot_nskip = 0;
    memset(&aot_s, 0, sizeof aot_s);
    memset(aot_recent, 0, sizeof aot_recent);
    memset(aot_seen, 0, sizeof aot_seen);
    aot_epoch++;
    aot_map_gen = ~0u;
}
static void bart_scan(void) {
    bart_drop();
    ncandidates = 0;
    DIR *dir = opendir(BART_DIR);
    if (!dir) {
        printf("BART no directory\n");
        return;
    }
    for (struct dirent *e; ncandidates < 6 && (e = readdir(dir));) {
        const char *name = e->d_name;
        size_t n = strlen(name);
        if (n < 5 || n >= 54 || (name[0] != 'b' && name[0] != 'B') ||
            strcasecmp(name + n - 4, ".bin"))
            continue;
        Candidate *c = &candidates[ncandidates];
        snprintf(c->path, sizeof c->path, BART_DIR "/%s", name);
        FILE *file = fopen(c->path, "rb");
        if (!file)
            continue;
        u32 h[2];
        bool ok = !fseek(file, 80, SEEK_SET) && fread(h, 1, 8, file) == 8 &&
                  h[0] == 0x54524142 && !fseek(file, 80 + 128, SEEK_SET) &&
                  fread(&c->hint, 1, 128, file) == 128 && c->hint.count <= 51 &&
                  c->hint.count > 0 && c->hint.pos < 0xa0000;
        fclose(file);
        if (ok) {
            c->disabled = false;
            c->retries = 0;
            ncandidates++;
        }
    }
    closedir(dir);
    printf("BART installed=%u\n", ncandidates);
}
static void bart_check(CPUI386 *cpu) {
    static u32 until, last_hit;
    if (atomic_load_explicit(&bart_pending, memory_order_relaxed) &&
        atomic_exchange(&bart_pending, false)) {
        bart_scan();
        until = cpu->cycle;
    }
    if (!ncandidates || (s32)((u32)cpu->cycle - until) < 0)
        return;
    until = (u32)cpu->cycle + (bart ? 65536 : 8192);
    if (bart) {
        if (bart_calls != last_hit) {
            last_hit = bart_calls;
            return;
        }
        if (aot_same(cpu->phys_mem, aot_s.rs, AOT_SIGNATURE))
            return;
        bart_drop();
    }
    if (!aot_real(cpu) || cpu->phys_mem_size < 0xa0000)
        return;
    for (unsigned i = 0; i < ncandidates; i++) {
        Candidate *c = &candidates[i];
        if (c->disabled)
            continue;
        for (unsigned j = 0; j < c->hint.count; j++) {
            u32 rs = cpu->seg[1].sel - c->hint.segs[j];
            u32 pos = c->hint.pos + (rs << 4);
            if (pos > 0xa0000 - 16 ||
                memcmp(cpu->phys_mem + pos, c->hint.key, 16))
                continue;
            size_t bytes = 0;
            bart = bart_load(c->path, &bytes);
            if (bart) {
                bart_detects++;
                aot_detect(cpu);
                if (aot_on) {
                    bart_watch_lo = AOT_LO + (aot_s.rs << 4);
                    bart_watch_hi = AOT_HI + (aot_s.rs << 4);
                    bart_dirty = false;
                    ftlb_flush(cpu);
                    printf("BART active %s generation=%u shift=%d v86=%d\n",
                           c->path, (unsigned)bart->generation, (int)aot_s.rs,
                           !!(cpu->flags & VM));
                    return;
                }
                bart_drop();
                c->disabled = ++c->retries >= 3;
                until = (u32)cpu->cycle + 262144;
                printf("BART stale %s attempt=%u\n", c->path, c->retries);
                return;
            }
            printf("BART rejected %s\n", c->path);
            c->disabled = true;
            break;
        }
    }
}
static atomic_bool bart_enabled = true;
void bart_optimize(int enabled) { atomic_store(&bart_enabled, enabled != 0); }
static void bart_report(void) {
    static int64_t start;
    static u32 flips, calls, native, interp, single, miss, outside, changed,
        smc, checks;
    int64_t now = bart_us();
    if (now - start < 2000000)
        return;
    if (start && (bart_flips != flips || bart_calls != calls))
        printf("BART us=%u flips=%u native=%u interp=%u calls=%u single=%u "
               "miss=%u outside=%u changed=%u smc=%u map=%u\n",
               (unsigned)(now - start), (unsigned)(bart_flips - flips),
               (unsigned)(insns_native - native),
               (unsigned)(insns_interp - interp),
               (unsigned)(bart_calls - calls), (unsigned)(bart_single - single),
               (unsigned)(bart_miss - miss), (unsigned)(bart_outside - outside),
               (unsigned)(bart_changed - changed),
               (unsigned)(aot_smc_exits - smc),
               (unsigned)(aot_map_checks - checks));
    if (start &&
        (bart_flips != flips || bart_calls != calls || bart_reject_mode)) {
        printf("BART fused=%u checks=%u bytes=%u attempts=%u mismatch=%x "
               "pte=%x val=%x mode=%x refused=%u\n",
               (unsigned)bart_fused, (unsigned)bart_checks,
               (unsigned)bart_checked_bytes, (unsigned)bart_detects,
               (unsigned)bart_reject_ip, (unsigned)bart_pte,
               (unsigned)bart_map_value, (unsigned)bart_reject_mode,
               (unsigned)aot_map_bad);
    }
    bart_fused = bart_checks = bart_checked_bytes = bart_detects =
        bart_reject_ip = bart_reject_mode = 0;
    start = now;
    flips = bart_flips;
    calls = bart_calls;
    native = insns_native;
    interp = insns_interp;
    single = bart_single;
    miss = bart_miss;
    outside = bart_outside;
    changed = bart_changed;
    smc = aot_smc_exits;
    checks = aot_map_checks;
}
