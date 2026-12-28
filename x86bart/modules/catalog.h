#include "dos-bank.h"
static bool bart_known_mode(u16 mode) { return mode <= BART_WIN16 || mode == BART_DRIVER || mode == BART_BOOT || mode == BART_KERNEL || mode == BART_DOS_BANK; }
#include "full-format.h"
#include "le-format.h"
#ifdef BUILD_ESP32
_Static_assert(sizeof(Bart) == 256, "ABI");
static bool bart_contains(const void *p, size_t n, size_t bytes) {
    return n <= bytes && (uintptr_t)p - 0x4a000000u <= bytes - n;
}
int bart_le_check(void *payload,size_t bytes);
int bart_le_check(void *payload,size_t bytes) {
    return bytes>=256 && bart_le_valid(payload,(u8 *)payload+128,bytes) && bart_le_records_valid(payload,payload) ? 0 : -1;
}
int bart_full_check(void *payload,size_t bytes);
int bart_full_check(void *payload,size_t bytes) {
    return bytes>=256 && bart_full_valid(payload,(u8 *)payload+128,bytes) ? 0 : -1;
}
int bart_bind(void *payload, size_t bytes) {
    Bart *m = payload;
    const void *abi[] = {
#include "abi.h"
    };
    if (bytes < sizeof(*m) || bytes > 0x300000 || m->magic != 0x54524142 ||
        m->abi != 1 || !bart_known_mode(m->hint.segs[HINT_MODE]) || bytes != m->bytes || m->functions > MAX_FUNCTIONS ||
        m->signature >= m->functions || m->lo >= m->hi || m->hi > 0xa0000 ||
        (m->hint.segs[HINT_MODE] == BART_DOS_BANK && (m->signature || !bank_valid(&m->hint))) ||
        m->shift < 14 || m->shift > 30 || (1u << (32 - m->shift)) != m->slots ||
        !bart_contains(m->hash, m->slots * sizeof(AotEntry), bytes) ||
        !bart_contains(m->fn, m->functions * sizeof(AotFn *), bytes) ||
        !bart_contains(m->range, m->functions * sizeof(AotRange), bytes) ||
        !bart_contains(m->segs, m->functions * sizeof(u16), bytes) ||
        !bart_contains(m->reloc, sizeof(u32), bytes) ||
        !bart_contains(m->image, m->hi - m->lo, bytes))
        return -1;
    _Static_assert(sizeof(abi) <= sizeof(m->table), "Runtime ABI table");
    memcpy(m->table, abi, sizeof(abi));
    return 0;
}
#elif defined(BART_LINKED)
static void bart_unload(void) {}
static void *bart_load(const char *path, size_t *bytes) {
    static Bart m;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    u32 h[16];
    bool ok = !fseek(f, 80, SEEK_SET) && fread(h, sizeof h, 1, f) == 1 &&
              h[1] == 1 && h[3] == AOT_LO && h[4] == AOT_HI && h[5] == AOT_FUNCS &&
              h[6] == AOT_HASH_N && h[7] == AOT_HASH_SHIFT && h[8] == AOT_SIGNATURE &&
              !fseek(f, 208, SEEK_SET) && fread(&m.hint, sizeof m.hint, 1, f) == 1 &&
              m.hint.pos == aot_range[AOT_SIGNATURE].lo && m.hint.pos - AOT_LO <= AOT_HI - AOT_LO - 16 &&
              !memcmp(m.hint.key, aot_image + (m.hint.pos - AOT_LO), 16);
    fclose(f);
    if (!ok) return NULL;
    m.abi = h[1];
    m.generation = h[2];
    *bytes = h[15];
    return &m;
}
#elif defined(BART_PRIMARY_RV32)
#include "dos-primary-rv.h"
#else
static void *bart_library;
static void bart_unload(void) {
    if (bart_library) {
        dlclose(bart_library);
        bart_library = NULL;
    }
}
static void *bart_load(const char *path, size_t *bytes) {
    static Bart m;
    bart_unload();
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 80, SEEK_SET);
    size_t n = fread(&m, 1, 36, f);
    if (fseek(f, 80 + 128, SEEK_SET) || fread(&m.hint, 1, 128, f) != 128) n = 0;
    fclose(f);
    if (n != 36 || m.magic != 0x54524142 || m.abi != 1 || !bart_known_mode(m.hint.segs[HINT_MODE]))
        return NULL;
    char p[160];
    snprintf(p, sizeof p, "%s.dylib", path);
    bart_library = dlopen(p, RTLD_NOW | RTLD_LOCAL);
    if (!bart_library) {
        fprintf(stderr, "BART dlopen %s\n", dlerror());
        return NULL;
    }
#define BART_SYMBOL(k)                                                         \
    m.k = dlsym(bart_library, "aot_" #k);                                      \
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
    enum { BART_USABLE, BART_STALE_ONCE, BART_STALE_TWICE, BART_DISABLED } state;
    u32 generation;
    u32 lo, hi, image_offset;
} Candidate;
static Candidate *candidates;
static unsigned ncandidates;
static Candidate *bart_active;
static struct {
    enum { BART_NO_CHALLENGER, BART_CHALLENGER_SEEN_ONCE } state;
    const Candidate *module;
} bart_challenger;
static struct {
    enum { HANDOFF_NONE, HANDOFF_REQUESTED, HANDOFF_TRIED } state;
    Candidate *to;
    u32 cycle;
} handoff;
static void bart_request_handoff(Candidate *c) {
    handoff.state = HANDOFF_REQUESTED;
    handoff.to = c;
}
enum { BART_IDLE_CHECK_CYCLES = 8192, BART_LOADED_CHECK_CYCLES = 65536, BART_STALE_CYCLES = 262144 };
typedef struct {
    u32 ip, base, cr0;
    u16 cs;
    u8 cpl, vm;
} BartSite;
typedef struct {
    unsigned long long count;
    BartSite first, last;
    char path[64];
    u32 generation;
    const Candidate *source;
    bool mixed;
} BartCommits;
static BartCommits bart_commits[2];
static BartSite bart_site(CPUI386 *cpu, u32 ip) {
    return (BartSite){ip, cpu->seg[SEG_CS].base, cpu->cr0, cpu->seg[SEG_CS].sel,
                      cpu->cpl, !!(cpu->flags & VM)};
}
static void bart_record_site(unsigned kind, BartSite site) {
    BartCommits *r = &bart_commits[kind == BART_WIN16];
    if (!r->count) {
        r->first = site;
        snprintf(r->path, sizeof(r->path), "%s", bart_active->path);
        r->generation = bart->generation;
    } else if (r->source != bart_active || r->generation != bart->generation) {
        if (strcmp(r->path, bart_active->path) || r->generation != bart->generation)
            r->mixed = true;
    }
    r->source = bart_active;
    r->last = site;
    r->count++;
}
static void bart_record_cpu_site(unsigned kind, CPUI386 *cpu, u32 ip) {
    bart_record_site(kind,bart_site(cpu,ip));
}
static void bart_print_site(const char *mode, const char *which, const BartSite *s) {
    printf("BART site mode=%s which=%s cs=%04x ip=%04x base=%08x linear=%08x "
           "cr0=%08x cpl=%u vm=%u pg=%u\n", mode, which, s->cs, (unsigned)s->ip,
           (unsigned)s->base, (unsigned)(s->base + s->ip), (unsigned)s->cr0,
           s->cpl, s->vm, (unsigned)(s->cr0 >> 31));
}
static unsigned long long bart_full_retired,bart_full_traps,bart_full_misses;
static unsigned long long le_retired,le_carry_commits,le_cross_commits;
static void bart_print_commits(void) {
    if (le_retired) printf("BART LE32 retired=%llu\n",le_retired);
    if (le_retired) printf("BART LE32 carry=%llu cross=%llu\n",le_carry_commits,le_cross_commits);
    if (bart_full_retired||bart_full_traps||bart_full_misses) printf("BART WIN16FULL retired=%llu fault=%llu fallback=%llu\n",bart_full_retired,bart_full_traps,bart_full_misses);
    for (unsigned i = 0; i < 2; i++) {
        const BartCommits *r = &bart_commits[i];
        const char *mode = i ? "WIN16" : "HMA";
        printf("BART committed mode=%s count=%llu module=%s generation=%u mixed=%d\n",
               mode, r->count, r->count ? r->path : "-", (unsigned)r->generation, r->mixed);
        if (r->count) {
            bart_print_site(mode, "first", &r->first);
            bart_print_site(mode, "last", &r->last);
        }
    }
}
static bool bart_handoff_tried_now(CPUI386 *cpu) {
    return handoff.state == HANDOFF_TRIED && handoff.cycle == (u32)cpu->cycle;
}
#include "ne-guard.h"
#include "ne-index.h"
static bool bart_is_ne(const Candidate *c) {
    return c && c->hint.segs[HINT_MODE] == BART_WIN16;
}
#ifndef BUILD_ESP32
static void *bart_full_host_lib;
#endif
#include "le-guard.h"
#include "full-step.h"
static int bart_ne_dispatch(CPUI386 *cpu, u32 ip, const u8 *fetched, u32 n) {
    if (bart_is_ne(bart_active) && bart_ne_step(cpu, ip, fetched, n)) {
        insns_native++;
        bart_calls++;
        bart_record_cpu_site(BART_WIN16, cpu, ip);
        return BART_DONE;
    }
    if (bart_handoff_tried_now(cpu))
        return BART_NOT_HANDLED;
    if (bart_is_ne(bart_active) && bart_ne_probe(cpu, &bart->hint, ip, fetched, n)) return BART_NOT_HANDLED;
    if (ne_request_handoff(cpu, ip, fetched, n)) return BART_HANDOFF;
    for (unsigned i = 0; i < ncandidates; i++) {
        Candidate *c = &candidates[i];
        if (c != bart_active && c->state != BART_DISABLED && bart_is_ne(c) &&
            bart_ne_probe(cpu, &c->hint, ip, fetched, n)) {
            bart_request_handoff(c);
            return BART_HANDOFF;
        }
    }
    return BART_NOT_HANDLED;
}
static bool bart_is_boot(const Candidate *);
static bool bart_is_bank(const Candidate *c) {
    return c && c->hint.segs[HINT_MODE] == BART_DOS_BANK;
}
static bool bart_same_bank_program(const Candidate *a, const Candidate *b) {
    return bart_is_bank(a) && bart_is_bank(b) && !memcmp(a->hint.segs + HINT_BANK_PROGRAM, b->hint.segs + HINT_BANK_PROGRAM, 32);
}
static bool bart_request_dos_handoff(CPUI386 *cpu, u32 ip) {
    u32 cs = cpu->seg[SEG_CS].sel, base = cs << 4;
    if (!ncandidates || bart_handoff_tried_now(cpu) ||
        !cpu->code16 || cpu->seg[SEG_CS].base != base || cpu->phys_mem_size < 0xa0000 ||
        base > 0xa0000 - 2 || !aot_mode_allows_native(cpu))
        return false;
    bool com = ip == 0x100 && cpu->phys_mem[base] == 0xcd && cpu->phys_mem[base+1] == 0x20;
    if (!com) {
        u32 psp = cpu->seg[SEG_DS].base;
        if (psp != cpu->seg[SEG_ES].base || psp > 0xa0000 - 4 || psp + 256 > base ||
            cpu->phys_mem[psp] != 0xcd || cpu->phys_mem[psp+1] != 0x20 ||
            cs >= (u32)(cpu->phys_mem[psp+2] | cpu->phys_mem[psp+3] << 8))
            return false;
    }
    for (unsigned i = 0; i < ncandidates; i++) {
        Candidate *c = &candidates[i];
        if (c->state == BART_DISABLED || bart_is_boot(c) || bart_protected(c) || c->hint.segs[HINT_MODE] == BART_KERNEL) continue;
        for (unsigned j = 0; j < c->hint.count; j++) {
            u32 rs = cs - c->hint.segs[j];
            if (bart_is_bank(c) && ((bart_same_bank_program(c, bart_active) && aot_s.rs == rs) ||
                ip != c->hint.segs[HINT_BANK_ENTRY] || !bank_in_range(&c->hint, ((cs - rs) << 16) | ip))) continue;
            if (bart_active == c && aot_s.rs == rs) continue;
            u32 pos = c->hint.pos + (rs << 4);
            if (base + ip - (rs << 4) - c->lo >= c->hi - c->lo) continue;
            if (pos <= 0xa0000 - 16 && !memcmp(cpu->phys_mem + pos, c->hint.key, 16)) {
                bart_request_handoff(c);
                return true;
            }
        }
    }
    return false;
}
static void bart_drop(void);
#ifdef AOT_VERIFY
static void aot_print_and_reset_verify_counts(void);
#endif
#ifdef BUILD_ESP32
extern void *bart_kernel_load(const char *,size_t *);
#else
static void *bart_kernel_load(const char *path, size_t *bytes) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    bool ok = bart_file_sealed(f,6);
    fclose(f);
    return ok ? bart_load(path,bytes) : NULL;
}
#endif
#include "boot-guard.h"
static void bart_drop(void) {
#ifdef AOT_VERIFY
    if (bart_stage != BART_NONE && bart->abi == 1) aot_print_and_reset_verify_counts();
#endif
    kernel_release();
    if (bart_is_full(bart_active)) {
        printf("BART owner module=%s generation=%u retired=%llu fault=%llu fallback=%llu\n",
            bart_active->path,(unsigned)bart->generation,bart_full_retired,bart_full_traps,bart_full_misses);
        bart_full_retired=bart_full_traps=bart_full_misses=0;
    }
#ifndef BUILD_ESP32
    free(bart_le_buffer); bart_le_buffer=NULL;
    if (bart_full_host_lib) {dlclose(bart_full_host_lib);bart_full_host_lib=NULL;}
#endif
    if (bart_stage != BART_NONE) {
        printf("BART unload generation=%u calls=%u\n",
               (unsigned)bart->generation, (unsigned)bart_calls);
        bart = NULL;
        bart_stage = BART_NONE;
        bart_unload();
    }
    bart_active = NULL;
    bart_challenger.state = BART_NO_CHALLENGER;
    bart_watch_lo = bart_watch_hi = 0;
    detect_ready = skip_list_ready = false;
    aot_nskip = 0;
    memset(&aot_s, 0, sizeof aot_s);
    memset(aot_recent, 0, sizeof aot_recent);
    memset(aot_seen, 0, sizeof aot_seen);
    aot_code_check_epoch++;
    aot_map = AOT_MAP_UNCHECKED;
}
static void bart_rebuild_catalog(void) {
#ifndef BUILD_ESP32
    static bool registered;
    if (!registered) {
        registered = true;
        atexit(bart_print_commits);
#ifdef BART_LE_REFERENCE_BASE
        atexit(le_print_original);
#endif
    }
#endif
    bart_print_commits();
    bart_commits[0].source = bart_commits[1].source = NULL;
    handoff.state = HANDOFF_NONE;
    bart_drop();
    bart_free(candidates);
    candidates = NULL;
    unsigned capacity = 0;
    ncandidates = 0;
    ne_index_read();
    bart_has_ne = ne_count != 0;
    bart_has_boot = false;
    bart_has_full = false;
    bart_has_le = false;
    le_reset();
    DIR *dir = opendir(BART_DIR);
    if (!dir) {
        printf("BART no directory\n");
        return;
    }
    for (struct dirent *e; (e = readdir(dir));) {
        const char *name = e->d_name;
        size_t n = strlen(name);
        if (n < 5 || n >= 54 || (name[0] != 'b' && name[0] != 'B') ||
            strcasecmp(name + n - 4, ".bin"))
            continue;
        Candidate entry = {0};
        Candidate *c = &entry;
        snprintf(c->path, sizeof c->path, BART_DIR "/%s", name);
        FILE *file = fopen(c->path, "rb");
        if (!file)
            continue;
        u32 h[16],outer[4];
        bool ok = fread(outer,1,16,file)==16 && !fseek(file, 80, SEEK_SET) && fread(h, 1, sizeof h, file) == sizeof h &&
                  h[0] == 0x54524142 && h[3] < h[4] && h[4] <= 0xa0000 &&
                  h[4] - h[3] <= h[15] && h[15] <= 0x300000 &&
                  h[14] - 0x4a000000u <= h[15] - (h[4] - h[3]) &&
                  !fseek(file, 80 + 128, SEEK_SET) &&
                  fread(&c->hint, 1, 128, file) == 128 && c->hint.count <= 51 &&
                  c->hint.count > 0 && c->hint.pos < 0xa0000 &&
                  ((h[1]==1 && bart_known_mode(c->hint.segs[HINT_MODE]) && (bart_is_boot(c) ? outer[0]==0x54524142 && outer[1]==0x50002 && outer[3]==0x4a000000 && outer[2]==h[15] && (boot_is_jump_hint(&c->hint) || boot_body(&c->hint)) : c->hint.segs[HINT_MODE]==BART_KERNEL ? outer[0]==0x54524142 && outer[1]==0x60002 && outer[3]==0x4a000000 && outer[2]==h[15] : outer[1]!=0x50002 && outer[1]!=0x60002)) ||
                   (outer[0]==0x54524142 && outer[1]==0x30002 && outer[3]==0x4a000000 &&
                    bart_full_valid(h,(const u8 *)&c->hint,outer[2])) ||
                   (outer[0]==0x54524142 && outer[1]==0x40002 && outer[3]==0x4a000000 &&
                    bart_le_valid(h,(const u8 *)&c->hint,outer[2])));
        if (ok && bart_is_bank(c))
            ok = outer[0] == 0x54524142 && outer[1] == 0x10002 && outer[2] == h[15] &&
                 outer[3] == 0x4a000000 && !h[8] && bank_valid(&c->hint);
        fclose(file);
        if (ok) {
            c->lo = h[3];
            c->hi = h[4];
            c->image_offset = 80 + h[14] - 0x4a000000u;
            c->state = BART_USABLE;
            c->generation = h[2];
            if (ncandidates == capacity) {
                unsigned next = capacity ? capacity * 2 : 8;
                Candidate *items = next <= BART_CATALOG_LIMIT ? bart_resize(candidates, next * sizeof(*items)) : NULL;
                if (!items) {
                    printf("BART catalog full\n");
                    break;
                }
                candidates = items;
                capacity = next;
            }
            bart_has_ne |= bart_is_ne(c);
            bart_has_boot |= bart_is_boot(c);
            bart_has_full |= bart_is_full(c);
            bart_has_le |= bart_le_kind(c);
            candidates[ncandidates++] = entry;
        }
    }
    closedir(dir);
    printf("BART installed=%u\n", ncandidates);
}
static bool bart_relocate_guard(FILE *f, const Candidate *c, u32 start, u32 count, u8 *bytes, u32 rs) {
    u32 h[16];
    if (fseek(f, 80, SEEK_SET) || fread(h, 1, sizeof h, f) != sizeof h ||
        h[1] != 1 || h[3] != c->lo || h[4] != c->hi || h[15] < 256 || h[15] > 0x300000)
        return false;
    u32 offset = h[13] - 0x4a000000u;
    if (offset > h[15] - 4 || fseek(f, 80 + offset, SEEK_SET))
        return false;
    u32 remaining = (h[15] - offset) / 4;
    u32 record, next = 0;
    while (remaining-- && fread(&record, sizeof record, 1, f) == 1) {
        u32 at = record & 0x7fffffffu;
        if (at == 0x7fffffffu) return true;
        if (at < next || at >= c->hi - c->lo) return false;
        next = at + 1;
        if (at >= start + count) return true;
        if (record != at || at < start || at + 1 >= start + count) continue;
        u8 *word = bytes + (at - start);
        u16 value = (word[0] | word[1] << 8) + rs;
        word[0] = value;
        word[1] = value >> 8;
        next++;
    }
    return false;
}
static bool bart_at_pc(const Candidate *c, CPUI386 *cpu, u32 rs) {
    u32 pc = (cpu->seg[1].sel << 4) + cpu->next_ip;
    u32 off = pc - (rs << 4) - c->lo;
    u32 length = c->hi - c->lo;
    if (off >= length) return false;
    u32 n = length - off < 8 ? length - off : 8;
    if (pc > 0xa0000 - n && !((c->hint.segs[HINT_MODE] == BART_HMA || c->hint.segs[HINT_MODE] == BART_KERNEL) && bart_hma_span_ok(cpu, pc, n))) return false;
    FILE *f = fopen(c->path, "rb");
    if (!f) return false;
    u32 prefix = off > 0, start = off - prefix;
    u32 count = prefix + n + (off + n < length);
    u8 guard[10];
    bool ok = !fseek(f, c->image_offset + start, SEEK_SET) && fread(guard, 1, count, f) == count;
    if (ok && memcmp(cpu->phys_mem + pc, guard + prefix, n)) {
        ok = rs && bart_relocate_guard(f, c, start, count, guard, rs) &&
             !memcmp(cpu->phys_mem + pc, guard + prefix, n);
    }
    fclose(f);
    return ok;
}
static bool bart_bank_unique(const Candidate *c, CPUI386 *cpu, u32 rs) {
    u32 ip = cpu->next_ip, cs = cpu->seg[SEG_CS].sel;
    if (!bank_has_key(c->path, ((cs - rs) << 16) | ip)) return false;
    for (unsigned i = 0; i < ncandidates; i++) {
        const Candidate *other = candidates + i;
        if (other == c || other->state == BART_DISABLED || !bart_is_bank(other)) continue;
        u32 shift = cs - other->hint.segs[0], pos = other->hint.pos + (shift << 4);
        u32 key = ((cs - shift) << 16) | ip;
        if (bank_in_range(&other->hint, key) && pos <= 0xa0000 - 16 &&
            !memcmp(cpu->phys_mem + pos, other->hint.key, 16) &&
            bart_at_pc(other, cpu, shift) && bank_has_key(other->path, key)) return false;
    }
    return true;
}
static void bart_update_active_module(CPUI386 *cpu) {
#ifdef BART_LE_REFERENCE_BASE
    le_observe_deployment(le_retired);
#endif
    static u32 next_check, calls_at_last_check;
    if (atomic_load_explicit(&bart_pending, memory_order_relaxed) &&
        atomic_exchange(&bart_pending, false)) {
        bart_rebuild_catalog();
        next_check = cpu->cycle;
    }
    const bool requested = handoff.state == HANDOFF_REQUESTED;
    Candidate *at = requested ? handoff.to : NULL;
    if (requested) {
        handoff.state = HANDOFF_TRIED;
        handoff.cycle = (u32)cpu->cycle;
    }
    if (bart_is_boot(at)) {
        boot_activate(cpu,at);
        return;
    }
    if (bart_is_boot(bart_active)) return;
    if (bart_is_ne(at) || bart_le_kind(at)) {
        bart_drop();
        size_t bytes = 0;
        if (bart_hold(bart_le_kind(at) ? bart_le_load(at->path,&bytes) : bart_load(at->path,&bytes)) && !memcmp(&at->hint, &bart->hint, sizeof(at->hint)) &&
            bart->functions == 1 && (bart_le_kind(at) || bart->signature == 0)) {
            bart_active = at;
            ne_last_load.state = NE_LOADED;
            ne_last_load.cycle = (u32)cpu->cycle;
            bart_detects++;
            printf("BART active %s generation=%u mode=%s\n", at->path, (unsigned)bart->generation, bart_le_kind(at) ? "LE32" : "WIN16");
        } else {
            bart_drop();
            at->state = BART_DISABLED;
            ne_reject_match(at);
            printf("BART rejected %s\n", at->path);
        }
        return;
    }
    if (!ncandidates || (!requested && (s32)((u32)cpu->cycle - next_check) < 0))
        return;
    next_check = (u32)cpu->cycle + (bart_stage != BART_NONE ? BART_LOADED_CHECK_CYCLES : BART_IDLE_CHECK_CYCLES);
    if (bart_stage != BART_NONE) {
        if (!requested && bart_calls != calls_at_last_check) {
            bart_challenger.state = BART_NO_CHALLENGER;
            calls_at_last_check = bart_calls;
            return;
        }
        if (bart_stage == BART_PLACED && !aot_same(cpu->phys_mem, aot_s.rs, AOT_SIGNATURE))
            bart_drop();
        else if (!requested && ncandidates == 1)
            return;
    }
    if (!aot_mode_allows_native(cpu) || cpu->phys_mem_size < 0xa0000)
        return;
    for (unsigned i = 0; i < ncandidates; i++) {
        Candidate *c = &candidates[i];
        if (c->state == BART_DISABLED || bart_is_boot(c) || bart_protected(c) || (requested ? c != at : c == bart_active))
            continue;
        for (unsigned j = 0; j < c->hint.count; j++) {
            u32 rs = cpu->seg[1].sel - c->hint.segs[j];
            if (bart_is_bank(c) && ((bart_same_bank_program(c, bart_active) && aot_s.rs == rs) ||
                !bank_in_range(&c->hint, (((u32)cpu->seg[1].sel - rs) << 16) | cpu->next_ip))) continue;
            u32 pos = c->hint.pos + (rs << 4);
            if ((c->hint.segs[HINT_MODE] == BART_KERNEL && pos < 0x100000) ||
                (pos > 0xa0000 - 16 && !((c->hint.segs[HINT_MODE] == BART_HMA || c->hint.segs[HINT_MODE] == BART_KERNEL) && bart_hma_span_ok(cpu, pos, 16))) ||
                memcmp(cpu->phys_mem + pos, c->hint.key, 16))
                continue;
            bool confirmed = bart_challenger.state == BART_CHALLENGER_SEEN_ONCE && bart_challenger.module == c;
            if (bart_stage != BART_NONE && !requested && !confirmed) {
                bart_challenger.state = BART_CHALLENGER_SEEN_ONCE;
                bart_challenger.module = c;
                return;
            }
            if (!bart_at_pc(c, cpu, rs))
                continue;
            if (bart_is_bank(c)) {
                if (!bart_bank_unique(c, cpu, rs)) continue;
#ifndef BUILD_ESP32
                FILE *file = fopen(c->path, "rb");
                bool ok = file && bart_file_sealed(file, 1);
                if (file) fclose(file);
                if (!ok) { c->state = BART_DISABLED; continue; }
#endif
            }
            if (bart_stage != BART_NONE)
                bart_drop();
            size_t bytes = 0;
            if (!bart_hold(c->hint.segs[HINT_MODE] == BART_KERNEL ? bart_kernel_load(c->path, &bytes) : bart_load(c->path, &bytes)) && bart_is_bank(c)) c->state = BART_DISABLED;
            if (bart_stage != BART_NONE && (memcmp(&c->hint,&bart->hint,sizeof(c->hint)) ||
                         (bart->hint.segs[HINT_MODE] == BART_KERNEL && !kernel_acquire()))) {
                bart_drop();
                c->state = BART_DISABLED;
            }
            if (bart_stage != BART_NONE) {
                bart_detects++;
                aot_detect(cpu);
                if (bart_stage == BART_PLACED && aot_s.rs == rs) {
                    bart_active = c;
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
                c->state = c->state == BART_USABLE ? BART_STALE_ONCE : c->state == BART_STALE_ONCE ? BART_STALE_TWICE : BART_DISABLED;
                next_check = (u32)cpu->cycle + BART_STALE_CYCLES;
                printf("BART stale %s attempt=%u\n", c->path, (unsigned)c->state);
                return;
            }
            printf("BART rejected %s\n", c->path);
            c->state = BART_DISABLED;
            break;
        }
    }
    bart_challenger.state = BART_NO_CHALLENGER;
}
static atomic_bool bart_enabled = true;
void bart_set_optimizations_enabled(int enabled) { atomic_store(&bart_enabled, enabled != 0); }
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
