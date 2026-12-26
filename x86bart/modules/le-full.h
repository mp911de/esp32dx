#include "le-code.h"
typedef struct LeFull {
    Candidate c;
    LeFullEntry run;
    BartRv rv;
    u8 *payload;
    u32 base, size;
    bool placed;
    unsigned long long retired, system, declined, checked;
    u8 *touched, *tried;
    struct { u32 count; u8 bytes[8]; } *missed;
} LeFull;
static LeFull *lef_modules;
static unsigned lef_total;
static unsigned long long lef_mismatch, lef_unowned, lef_skipped, lef_paired;
enum { LEF_RV_TRIES = 16 };
static unsigned long long lef_refused[256];
typedef struct { u32 page, root, until; const u8 *frame; LeFull *owner; } LePage;
static LePage lef_pages[1024];

static u8 *lef_pointer(CPUI386 *cpu, u32 seg, u32 off, u32 n, bool write)
{
    if (n <= 4 ? off >= cpu->seg[seg].ok[write][n >> 1]
               : cpu->seg[seg].ok[write][2] <= n - 4 || off >= cpu->seg[seg].ok[write][2] - (n - 4))
        return NULL;
    u8 *host;
    uword paddr;
    return fast_where(cpu, cpu->seg[seg].base + off, n, write, &host, &paddr) == 1 ? host : NULL;
}

static u32 lef_get(const u8 *p, u32 n)
{
    u32 v = 0;
    memcpy(&v, p, n > 4 ? 4 : n);
    return v;
}

static int lef_read(LeFrame *f, u32 seg, u32 off, u32 n, u32 *out)
{
    LeCall *call = (LeCall *)f;
    bool hold = n & LE_HOLD;
    n &= 255;
    u8 *p = lef_pointer(f->cookie, seg, off, n, hold);
    if (!p)
        return 0;
    if (hold)
        call->held = p;
    *out = lef_get(p, n);
    return 1;
}

static int lef_write(LeFrame *f, u32 seg, u32 off, u32 n, u32 v)
{
    LeCall *call = (LeCall *)f;
    u32 size = n & 255;
    u8 *p = n & LE_HOLD ? call->held : lef_pointer(f->cookie, seg, off, size, true);
    if (!p || call->writes == 12)
        return 0;
    call->log[call->writes].at = p;
    call->log[call->writes].value = v;
    call->log[call->writes++].size = size;
    return 1;
}

static void lef_commit(CPUI386 *cpu, const LeCall *call)
{
    const LeFrame *f = &call->guest;
    for (unsigned i = 0; i < call->writes; i++)
        memcpy(call->log[i].at, &call->log[i].value, call->log[i].size);
    for (unsigned i = 0; i < 8; i++)
        cpu->gprx[i].r32 = f->r[i];
    cpu->flags = f->flags;
    cpu->cc.mask = 0;
}

static bool lef_match(CPUI386 *cpu, const Candidate *c, u32 base)
{
    const u8 *h = (const u8 *)&c->hint;
    if (base > 0xffffffffu - (c->hi - c->lo))
        return false;
    for (unsigned i = 0; i < 3; i++)
        if (h[78 + i] < 1 || h[78 + i] > 16 || !le_bytes(cpu, base + bart_ne_word(h + 24 + 18 * i), h + 26 + 18 * i, h[78 + i]))
            return false;
    return true;
}

enum { LEF_CODE = 0x20000000, LEF_STACK = 4096, LEF_WORDS = 21, LEF_READ = 0xdead0004, LEF_WRITE = 0xdead0008 };
static u32 lef_ram[LEF_STACK / 4];

static bool lef_rv_call(BartRv *m, u32 pc)
{
    LeFrame *f = m->context;
    u32 *x = m->x;
    if (pc == LEF_WRITE) {
        x[10] = lef_write(f, x[11], x[12], x[13], x[14]);
        return true;
    }
    u8 *out = pc == LEF_READ ? rv_at(m, x[14], 4, true) : NULL;
    u32 value;
    if (!out)
        return false;
    x[10] = lef_read(f, x[11], x[12], x[13], &value);
    if (x[10])
        memcpy(out, &value, 4);
    return true;
}

static int lef_rv(LeFull *m, LeFrame *f, const u8 *at, u32 off)
{
    BartRv *rv = &m->rv;
    memcpy(lef_ram, f, LEF_WORDS * 4);
    lef_ram[LEF_WORDS] = 0;
    lef_ram[LEF_WORDS + 1] = LEF_READ;
    lef_ram[LEF_WORDS + 2] = LEF_WRITE;
    memset(rv->x, 0, sizeof(rv->x));
    rv->x[1] = RV_END;
    rv->x[2] = RV_RAM + LEF_STACK;
    rv->x[10] = RV_RAM;
    rv->x[11] = LEF_CODE;
    rv->x[12] = off;
    rv->area[1].host = (u8 *)at;
    rv->context = f;
    if (!bart_rv_run(rv, m->c.image, 200000)) {
        printf("BART LE32FULL stopped %s+%x pc=%x\n", m->c.path, off, rv->pc);
        exit(1);
    }
    if (rv->x[10])
        memcpy(f, lef_ram, LEF_WORDS * 4);
    return (int)rv->x[10];
}

static bool lef_rv_open(LeFull *m, FILE *file, const u32 h[16])
{
    m->payload = malloc(h[15]);
    RvOp *ops = calloc(h[15] / 2 + 1, sizeof(*ops));
    if (!m->payload || !ops || fseek(file, 80, SEEK_SET) || fread(m->payload, 1, h[15], file) != h[15])
        return false;
    m->rv = (BartRv){.payload = m->payload, .size = h[15], .ops = ops, .areas = 2, .call = lef_rv_call,
                     .area = {{RV_RAM, LEF_STACK, (u8 *)lef_ram, true}, {LEF_CODE, 16, NULL, false}}};
    m->c.image = h[6];
    return true;
}

static void lef_rv_sites(const char *path)
{
    FILE *f = fopen(path, "a");
    for (unsigned i = 0; f && i < lef_total; i++)
        for (u32 k = 0; lef_modules[i].rv.ops && k < lef_modules[i].rv.size / 2; k++)
            if (lef_modules[i].rv.ops[k].known)
                fprintf(f, "%s %x\n", lef_modules[i].c.path, 2 * k);
    if (f)
        fclose(f);
}

static LeFull *lef_find(CPUI386 *cpu, u32 ip, const u8 *at)
{
    u32 page = ip >> 12;
    const u8 *frame = at - (ip & 4095);
    LePage *entry = &lef_pages[(page ^ page >> 10) & 1023];
    if (entry->page == page && entry->root == cpu->cr3 && entry->frame == frame) {
        if (entry->owner && ip - entry->owner->base < entry->owner->size)
            return entry->owner;
        if (!entry->owner && (s32)(entry->until - (u32)cpu->cycle) > 0)
            return NULL;
    }
    LeFull *owner = NULL;
    for (unsigned i = 0; i < lef_total && !owner; i++) {
        LeFull *m = &lef_modules[i];
        if (m->placed && ip - m->base < m->size && lef_match(cpu, &m->c, m->base))
            owner = m;
    }
    for (unsigned i = 0; i < lef_total && !owner; i++) {
        LeFull *m = &lef_modules[i];
        if (m->placed && m->size >= 256)
            continue;
        const u8 *hint = (const u8 *)&m->c.hint;
        u32 anchor = bart_ne_word(hint + 24);
        uint64_t first = (ip >= m->size - 1 ? ip - (m->size - 1) : 0u) + (uint64_t)anchor, last = (uint64_t)ip + anchor;
        while (first <= last && last < UINT32_MAX - 15 && !owner) {
            u32 address = (u32)first, n = 4096 - (address & 4095);
            if (last - first < n)
                n = (u32)(last - first) + 1;
            const u8 *p = le_page(cpu, address, n);
            for (const u8 *hit = p; hit && (hit = memchr(hit, hint[26], (size_t)(p + n - hit))); hit++) {
                u32 found = address + (u32)(hit - p) - anchor;
                if (lef_match(cpu, &m->c, found)) {
                    if (!m->placed || m->base != found)
                        printf("BART LE32FULL placed %s base=%08x size=%u\n", m->c.path, found, m->size);
                    m->base = found;
                    m->placed = true;
                    owner = m;
                    break;
                }
                if (hit + 1 >= p + n)
                    break;
            }
            first += n;
        }
    }
    *entry = (LePage){page, cpu->cr3, (u32)cpu->cycle + (1u << 26), frame, owner};
    return owner;
}


static void lef_skip(void)
{
    lef_skipped += lef_expect.pending;
    lef_expect.pending = false;
}

static void lef_compare(CPUI386 *cpu, u32 ip, long cycle)
{
    lef_expect.pending = false;
    const LeFrame *f = &lef_expect.call.guest;
    if (cycle != lef_expect.cycle + 1) {
        lef_skipped++;
        if (getenv("BART_LE_SITES"))
            printf("BART LE32FULL skip %s %x cost=%ld next=%d\n", lef_expect.owner->c.path, lef_expect.ip - lef_expect.owner->base,
                   cycle - lef_expect.cycle, ip == f->ip);
        return;
    }
    refresh_flags(cpu);
    cpu->cc.mask = 0;
    bool same = ip == f->ip && cpu->flags == f->flags;
    for (unsigned i = 0; i < 8; i++)
        same &= cpu->gprx[i].r32 == f->r[i];
    for (unsigned i = 0; i < lef_expect.call.writes; i++)
        same &= !memcmp(lef_expect.call.log[i].at, &lef_expect.call.log[i].value, lef_expect.call.log[i].size);
    lef_expect.owner->checked++;
    if (same)
        return;
    if (lef_mismatch++ < 40) {
        u32 off = lef_expect.ip - lef_expect.owner->base;
        printf("BART LE32FULL mismatch %s+%x ip=%x/%x flags=%x/%x", lef_expect.owner->c.path, off, ip, f->ip, cpu->flags, f->flags);
        for (unsigned i = 0; i < 8; i++)
            if (cpu->gprx[i].r32 != f->r[i])
                printf(" r%u=%x/%x", i, cpu->gprx[i].r32, f->r[i]);
        printf("\n");
    }
}

static int lef_pair(LeFull *m, LeCall *call, const u8 *at, u32 off)
{
    LeCall rv = *call;
    int native = m->run(&call->guest, at, off), code = lef_rv(m, &rv.guest, at, off);
    bool same = native == code;
    if (same && native) {
        same = !memcmp(&call->guest, &rv.guest, LEF_WORDS * 4) && call->writes == rv.writes;
        for (unsigned i = 0; same && i < call->writes; i++)
            same = call->log[i].at == rv.log[i].at && call->log[i].size == rv.log[i].size &&
                   !memcmp(&call->log[i].value, &rv.log[i].value, call->log[i].size > 4 ? 4 : call->log[i].size);
    }
    m->tried[off]++;
    lef_paired++;
    if (!same && lef_mismatch++ < 40)
        printf("BART LE32FULL mismatch %s+%x rv32=%d native=%d\n", m->c.path, off, code, native);
    return native;
}

static int lef_step(CPUI386 *cpu, u32 ip, const u8 *at, LeCall *call, LeFull **owner)
{
    LeFull *m = le_mode(cpu) ? lef_find(cpu, ip, at) : NULL;
    *owner = m;
    if (!m) {
        lef_unowned++;
        return 0;
    }
    refresh_flags(cpu);
    cpu->cc.mask = 0;
    LeFrame *f = &call->guest;
    for (unsigned i = 0; i < 8; i++)
        f->r[i] = cpu->gprx[i].r32;
    for (unsigned i = 0; i < 6; i++)
        f->seg[i] = cpu->seg[i].sel;
    f->ip = ip;
    f->flags = cpu->flags;
    f->stackmask = cpu->sp_mask;
    f->flagmask = cpu->flags_mask;
    f->cookie = cpu;
    f->read = lef_read;
    f->write = lef_write;
    call->held = NULL;
    call->writes = 0;
    u32 off = ip - m->base;
    int rc = !m->run ? lef_rv(m, f, at, off) : m->rv.ops && m->tried[off] < LEF_RV_TRIES ? lef_pair(m, call, at, off) : m->run(f, at, off);
    if (!rc) {
        m->declined++;
        lef_refused[*at]++;
        m->missed[ip - m->base].count++;
        memcpy(m->missed[ip - m->base].bytes, at, 8);
    } else if (rc == 1) {
        m->touched[ip - m->base] = 1;
    }
    return rc;
}

static void lef_count(LeFull *m, bool system)
{
    if (system)
        m->system++;
    else
        m->retired++;
}

static void lef_report(void)
{
    if (!lef_total)
        return;
    for (unsigned i = 0; i < lef_total; i++) {
        LeFull *m = &lef_modules[i];
        u32 sites = 0;
        for (u32 k = 0; k < m->size; k++)
            sites += m->touched[k] & 1;
        if (m->retired || m->system || m->declined || m->checked)
            printf("BART LE32FULL %s native=%llu system=%llu declined=%llu checked=%llu sites=%u\n", m->c.path, m->retired,
                   m->system, m->declined, m->checked, sites);
    }
    FILE *sites = getenv("BART_LE_SITES") ? fopen(getenv("BART_LE_SITES"), "w") : NULL;
    for (unsigned i = 0; sites && i < lef_total; i++)
        for (u32 k = 0; k < lef_modules[i].size; k++)
            if (lef_modules[i].missed[k].count || lef_modules[i].touched[k]) {
                fprintf(sites, "%s %x %u %u ", lef_modules[i].c.path, k, lef_modules[i].touched[k], lef_modules[i].missed[k].count);
                for (int b = 0; b < 8; b++)
                    fprintf(sites, "%02x", lef_modules[i].missed[k].bytes[b]);
                fprintf(sites, "\n");
            }
    if (sites)
        fclose(sites);
    if (getenv("BART_RV_SITES"))
        lef_rv_sites(getenv("BART_RV_SITES"));
    printf("BART LE32FULL unowned=%llu mismatch=%llu skipped=%llu\n", lef_unowned, lef_mismatch, lef_skipped);
    for (unsigned i = 0; i < 256; i++)
        if (lef_refused[i])
            printf("BART LE32FULL refused opcode=%02x count=%llu\n", i, lef_refused[i]);
}

static void lef_scan(void)
{
    static bool registered;
    if (lef_total || !getenv("BART_LE_FULL"))
        return;
    if (!registered)
        atexit(lef_report);
    registered = true;
    lef_check = !strcmp(getenv("BART_LE_FULL"), "check");
    DIR *dir = opendir(BART_DIR);
    if (!dir)
        return;
    lef_modules = calloc(256, sizeof(*lef_modules));
    for (struct dirent *e; (e = readdir(dir)) && lef_total < 256;) {
        size_t n = strlen(e->d_name);
        if (n < 5 || n > 48 || e->d_name[0] != 'l' || strcmp(e->d_name + n - 4, ".bin"))
            continue;
        LeFull *m = &lef_modules[lef_total];
        memset(m, 0, sizeof(*m));
        snprintf(m->c.path, sizeof(m->c.path), BART_DIR "/%s", e->d_name);
        u32 h[16];
        FILE *file = fopen(m->c.path, "rb");
        bool ok = file && bart_file_sealed(file, 4) && !fseek(file, 80, SEEK_SET) && fread(h, 1, 64, file) == 64 &&
                  h[0] == 0x54524142 && h[1] == 0x20004 && h[4] <= 0xa0000 && !fseek(file, 208, SEEK_SET) &&
                  fread(&m->c.hint, 1, 128, file) == 128;
        m->run = ok ? lef_host(m->c.path) : NULL;
        bool rv = ok && lef_rv_open(m, file, h);
        ok = ok && (m->run || rv);
        if (file)
            fclose(file);
        if (!ok) {
            printf("BART LE32FULL rejected %s\n", e->d_name);
            continue;
        }
        m->c.hi = m->size = h[4];
        m->touched = calloc(1, m->size);
        m->tried = calloc(1, m->size);
        m->missed = calloc(m->size, sizeof(*m->missed));
        lef_total++;
    }
    closedir(dir);
    lef_on = lef_total != 0;
    printf("BART LE32FULL installed=%u check=%d\n", lef_total, lef_check);
}

static bool lef_string(CPUI386 *cpu, LeCall *call, int *steps, int ins_steps)
{
    LeFrame *f = &call->guest;
    u32 kind = f->a & 15, n = (f->a >> 4) & 15, rep = f->c;
    if (f->a >> 8 || cpu->sp_mask != 0xffffffffu)
        return false;
    int dir = cpu->flags & DF ? -(int)n : (int)n;
    bool two = kind < 2, write = kind == 0 || kind == 2;
    u32 count = rep ? f->r[1] : 1, si = f->r[6], di = f->r[7];
    static const int costs[] = {0, 9, 0, 0, 8};
    int each = kind == 0 ? MOVS_STEPS : kind == 2 ? STOS_STEPS : costs[kind];
    int left = rep ? ins_steps - (cpu->repeating ? 0 : 5) : *steps;
    if (rep && (int64_t)count * each > left)
        return false;
    if (!count) {
        *steps = left;
        cpu->repeating = false;
        return true;
    }
    u32 ls = cpu->seg[f->b].base + si, ld = cpu->seg[SEG_ES].base + di;
    u32 room = dir > 0 ? (4096 - (ld & 4095)) / n : (ld & 4095) / n + 1;
    if (two) {
        u32 other = dir > 0 ? (4096 - (ls & 4095)) / n : (ls & 4095) / n + 1;
        if (other < room)
            room = other;
    }
    if (count > room || (rep && (((two ? ls : 0) | ld) & (n - 1))))
        return false;
    u32 span = (count - 1) * n;
    u32 dlow = dir > 0 ? di : di - span, slow = dir > 0 ? si : si - span;
    if ((dir > 0 ? di + span < di : dlow > di) || (two && (dir > 0 ? si + span < si : slow > si)))
        return false;
    u8 *d = lef_pointer(cpu, SEG_ES, di, n, write), *s = two ? lef_pointer(cpu, f->b, si, n, false) : NULL;
    if (!d || !lef_pointer(cpu, SEG_ES, dir > 0 ? di + span : dlow, n, write) ||
        (two && (!s || !lef_pointer(cpu, f->b, dir > 0 ? si + span : slow, n, false))))
        return false;
    u32 done = 0, x = f->r[0], y = 0;
    bool stop = false;
    if (n < 4)
        x &= (1u << (8 * n)) - 1;
    while (done < count && !stop) {
        if (two)
            x = lef_get(s + (long)done * dir, n);
        if (write) {
            memcpy(d + (long)done * dir, &x, n);
        } else {
            y = lef_get(d + (long)done * dir, n);
            stop = rep && (x == y) == (rep == 2);
        }
        done++;
    }
    if (two)
        cpu->gprx[6].r32 = si + done * dir;
    cpu->gprx[7].r32 = di + done * dir;
    if (rep) {
        cpu->gprx[1].r32 = count - done;
        *steps = left - (int)done * each;
        cpu->repeating = false;
    }
    if (!write) {
        cpu->cc.src1 = n == 1 ? sext8(x) : n == 2 ? sext16(x) : x;
        cpu->cc.src2 = n == 1 ? sext8(y) : n == 2 ? sext16(y) : y;
        cpu->cc.dst = n == 1 ? sext8(x - y) : n == 2 ? sext16(x - y) : x - y;
        cpu->cc.op = CC_SUB;
        cpu->cc.mask = CF | PF | AF | ZF | SF | OF;
    }
    return true;
}

static bool lef_interrupt(CPUI386 *cpu, u32 ip, u32 next, u8 number)
{
    u8 opcode;
    cpu->next_ip = ip;
    TRY(fetch8pf(cpu, &opcode));
    cpu->ip = ip;
    cpu->next_ip = next;
    COUNT_STEPS(1);
    const bool opsz16 = false;
    INT(number, limm, 0)
    return true;
}
