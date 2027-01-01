#include <stdlib.h>
#include <string.h>
#include "bartfile-dos.h"
#include "cle.h"

enum { NEVER = 1023, NO_ENTRY = 4095, ALWAYS = -1, NEAR = 11, STEPS = 16, MARKS = 48, EARLY = 8 };
enum { FUNCTIONS = NO_ENTRY << 3, INSTRUCTIONS = 1 << 18, BANK = 1 << 21, SETS_LEAST = 8, SETS = 128, FAR = 8 };
enum { CHECK, GUARD, INTERP, PLAIN = 2 << 4 };
_Static_assert(sizeof(BartfilePoint) == 20 && sizeof(BartfileEntry) == BARTFILE_ENTRY && sizeof(BartfileUnit) == 8 && BARTFILE_CONSTANTS + 1 < 1 << 3, "index");

typedef BartfileReader Stream;

static inline uint32_t offsets(const BartfileProgram *p) { return p->dos.kind >= BARTFILE_FLAT ? 0xfffff : 0xffff; }

uint32_t bartfile_dos_offset(const BartfileProgram *p, uint32_t key) { return key & offsets(p); }

uint32_t bartfile_dos_segment(const BartfileProgram *p, uint32_t key) { return key >> (p->dos.kind >= BARTFILE_FLAT ? 20 : 16); }

uint32_t bartfile_dos_place(const BartfileProgram *p, uint32_t key)
{
    const uint32_t n = bartfile_dos_segment(p, key) - p->dos.base;
    uint32_t at = 0;
    if (p->dos.kind == BARTFILE_PARAGRAPH) return n * 16 + (key & 0xffff);
    for (uint32_t i = 0; i < n && i < p->head.nsegment; i++) at += cle_u32(p->row + sizeof(BartfileRow) * i);
    return at + bartfile_dos_offset(p, key);
}

static uint32_t number(Stream *s)
{
    uint32_t v = 0;
    for (unsigned shift = 0; shift < 35; shift += 7) {
        if (s->at == s->end) break;
        const uint8_t byte = *s->at++;
        v |= (uint32_t)(byte & 127) << shift;
        if (byte < 128) return v;
    }
    s->bad = true;
    return 0;
}

static unsigned nibble(Stream *s)
{
    if (s->n / 2 >= (size_t)(s->end - s->at)) {
        s->bad = true;
        return 0;
    }
    const unsigned v = s->at[s->n / 2] >> s->n % 2 * 4 & 15;
    s->n++;
    return v;
}

static Stream stream(const BartfileProgram *p, BartfileStream which, uint32_t offset)
{
    return (Stream){ .at = p->stream[which] + offset, .end = p->stream[which + 1] };
}

static inline uint32_t take(const uint8_t **at)
{
    uint32_t v = 0;
    for (unsigned shift = 0;; shift += 7) {
        const uint8_t byte = *(*at)++;
        v |= (uint32_t)(byte & 127) << shift;
        if (byte < 128) return v;
    }
}

typedef uint16_t __attribute__((may_alias)) Half;

static inline uint32_t half(const uint8_t *at) { return *(const Half *)at; }

static inline unsigned what(const BartfileProgram *p, uint32_t to)
{
    const uint32_t bodies = p->word[BARTFILE_BODIES];
    if (to < bodies || to >= p->word[BARTFILE_STUBS]) return PLAIN;
    const BartfileBody *run = p->body + p->near[(to - bodies) >> NEAR];
    while (to - bodies >= 2u * run->end) run++;
    return run->what;
}

static inline uint32_t called(const BartfileProgram *p, uint32_t at, uint32_t w)
{
    if ((w & 0xfc03) == 0xa002) return cle_u32(p->bank + BARTFILE_JUMPS + (w >> 2 & 255) * 4) - BARTFILE_ADDRESS - p->at;
    if ((w & 0xfff) != 0xef) return 0;
    const uint32_t v = w | half(p->bank + at + 2) << 16;
    return at + ((v >> 31 ? 0xfff00000 : 0) | (v & 0xff000) | (v >> 9 & 0x800) | (v >> 20 & 0x7fe));
}

static inline unsigned further(const BartfileProgram *p, uint32_t at, uint32_t w) { return what(p, called(p, at, w)); }

static inline unsigned step_over(const BartfileProgram *p, uint32_t *at)
{
    const uint32_t w = half(p->bank + *at);
    unsigned t = PLAIN;
    if ((w & 0xfc03) == 0xa002) t = p->slot[w >> 2 & 255];
    else if ((w & 3) == 3) {
        t = further(p, *at, w);
        *at += 2;
    }
    *at += t >> 4;
    return t & 15;
}

static inline uint32_t branches(const BartfileProgram *p, uint32_t at, uint32_t bodies)
{
    for (; at < bodies; at += 2) {
        const uint8_t *b = p->bank + at;
        if ((*b & 3) == 2) break;
        if ((*b & 3) == 1) {
            if (b[1] >> 5 < 5) break;
        } else if ((*b & 127) == 0x63 || ((*b & 127) == 0x6f && !(*b >> 7 | (b[1] & 15)))) at += 2;
        else break;
    }
    return at;
}

typedef struct {
    bool interpreted, checked, counted;
} Head;

static __attribute__((noinline)) uint32_t head(const BartfileProgram *p, uint32_t *at, Head *k, Stream *lengths)
{
    if (bartfile_marks_data(half(p->bank + *at))) *at += 2;
    uint32_t w = half(p->bank + *at), to = called(p, *at, w);
    *k = (Head){ .counted = true };
    if (w == p->calls[CHECK] || w == p->calls[GUARD] || to == p->word[BARTFILE_CHECK] || to == p->word[BARTFILE_GUARD]) {
        k->checked = true;
        *at += ((w & 3) == 3 ? 4 : 2) + (to == p->word[BARTFILE_GUARD] ? 2 : 0);
        w = half(p->bank + *at);
        to = called(p, *at, w);
    }
    if (p->timer_clock) {
        uint32_t n = 0;
        unsigned part;
        do n += part = nibble(lengths); while (part == 15);
        if (n) return n;
    } else if ((w & 0xef83) == (1 | 26 << 7)) {
        *at += 2;
        return (w >> 12 & 1) * 32 - (w >> 2 & 31);
    } else if (w == (0x13 | 26 << 7 | (26 << 15 & 0xffff)) && (p->bank[*at + 2] & 15) == 26 >> 1) {
        *at += 4;
        return 0x1000 - (half(p->bank + *at - 2) >> 4);
    }
    k->counted = false;
    k->interpreted = to == p->word[BARTFILE_INTERP];
    return 1;
}

static uint32_t begin(const BartfileProgram *p, BartfileWalk *w)
{
    const uint32_t mark = number(&w->starts), apart = number(&w->starts);
    (void)p;
    w->key += apart >> 1 ^ (apart & 1 ? 0xffffffff : 0);
    w->functions += mark >> 1 & 1;
    w->left = NEVER;
    if (w->starts.at < w->starts.end) {
        Stream s = w->starts;
        w->left = number(&s) >> 2;
        if (!w->left || w->left >= NEVER) w->bad = true;
    }
    return mark & BARTFILE_INNER;
}

bool bartfile_dos_next(const BartfileProgram *p, BartfileWalk *w, BartfileBlock *k)
{
    const uint32_t bodies = p->word[BARTFILE_BODIES], ninsn = p->dos.ninsn, mask = offsets(p);
    const uint8_t *const expected = p->stream[BARTFILE_EXPECTED];
    uint32_t at = w->bank, insn = w->insn;
    if (w->bad || at >= bodies) return false;
    const bool inner = !w->left && begin(p, w);
    if (w->left != NEVER) w->left--;
    if (!w->functions || w->functions > p->head.nfunction) w->bad = true;
    *k = (BartfileBlock){ .bank = at, .key = w->key, .function = w->functions - 1, .inner = inner };
    Head how;
    const uint32_t n = head(p, &at, &how, &w->lengths), from = w->key & mask;
    uint32_t ip = from;
    k->checked = how.checked;
    k->counted = how.counted;
    k->interpreted = how.interpreted && !inner;
    if (n > ninsn - insn) w->bad = true;
    for (const uint32_t end = insn + n; insn < end && !w->bad; insn++) {
        unsigned length, count = 1;
        const bool usual = expected[insn / 8] >> insn % 8 & 1;
        if (!usual) {
            unsigned part;
            count = 0;
            do count += part = nibble(&w->lengths); while (part == 15);
            length = nibble(&w->lengths);
        }
        for (; count && at < bodies; count--) {
            const unsigned got = step_over(p, &at);
            if (usual) length = got;
        }
        if (count || !length || at > bodies) w->bad = true;
        ip += length;
    }
    w->insn = insn;
    w->bytes = ip - from;
    w->key = (w->key & ~mask) | (ip & mask);
    w->bank = branches(p, at, bodies);
    w->bad |= w->starts.bad || w->lengths.bad;
    return !w->bad;
}

typedef struct {
    uint32_t key, bank, function, left, lengths;
    bool inner, counted;
} Place;

static inline uint32_t pair(const uint8_t *at) { return at[0] | (uint32_t)at[1] << 8; }

__attribute__((always_inline)) static inline bool skip(const BartfileProgram *p, const BartfileWalk *w, const bool by_key, const uint32_t target, Place *out)
{
    const uint8_t *const bank = p->bank, *const lengths = p->stream[BARTFILE_LENGTHS], *const slot = p->slot;
    const uint8_t *const to = bank + target, *expected = p->stream[BARTFILE_EXPECTED] + w->insn / 8, *at = bank + w->bank;
    const uint8_t *volatile kept = w->starts.at;
    volatile uint32_t functions = w->functions;
    if (by_key && target > p->last) return false;
    uint32_t marks = (*expected++ | 0x100u) >> w->insn % 8, key = w->key, left = w->left == NEVER ? (uint32_t)ALWAYS : w->left, next = w->lengths.n;
    for (;;) {
        bool inner = false;
        if (!left) {
            const uint8_t *starts = kept;
            const uint32_t mark = take(&starts), apart = take(&starts);
            kept = starts;
            key += apart >> 1 ^ -(apart & 1);
            functions += mark >> 1 & 1;
            inner = mark & BARTFILE_INNER;
            left = ALWAYS;
            if (starts < w->starts.end) left = take(&starts) >> 2;
        }
        left--;
        if (by_key && key >= target && !inner) {
            *out = (Place){ .key = key, .bank = (uint32_t)(at - bank), .function = functions - 1, .lengths = next };
            return key == target;
        }
        uint32_t n, h = half(at);
        bool counted = true;
        if (!p->timer_clock && h >> 7 == (32 | 26) && (h & 3) == 1) {
            n = 32 - (h >> 2 & 31);
            at += 2;
        } else if (!p->timer_clock && h == p->calls[INTERP]) {
            n = 1;
            counted = false;
        } else {
            Head how;
            uint32_t place = (uint32_t)(at - bank);
            Stream s = { .at = lengths, .end = p->stream[BARTFILE_LENGTHS + 1], .n = next };
            n = head(p, &place, &how, &s);
            next = s.n;
            at = bank + place;
            counted = how.counted;
        }
        if (!by_key) *out = (Place){ .key = key, .inner = inner, .counted = counted };
        do {
            if (!by_key && at + 1 < to) {
                out->key = key;
                out->left = n;
            }
            if (marks == 1) marks = *expected++ | 0x100u;
            const bool usual = marks & 1;
            marks >>= 1;
            if (usual) {
                h = half(at);
                unsigned t;
                if ((h & 0xfc03) == 0xa002) t = slot[h >> 2 & 255];
                else {
                    t = further(p, (uint32_t)(at - bank), h);
                    at += 2;
                }
                at += t >> 4;
                key += t & 15;
                continue;
            }
            uint32_t two = pair(lengths + next / 2) >> (next & 1) * 4;
            unsigned count = two & 15;
            next += 2;
            while ((two & 15) == 15) {
                two = pair(lengths + (next - 1) / 2) >> (next - 1 & 1) * 4;
                count += two & 15;
                next++;
            }
            key += two >> 4 & 15;
            for (; count; count--) {
                h = half(at);
                if ((h & 0xfc03) == 0xa002) at += slot[h >> 2 & 255] >> 4;
                else if ((h & 3) != 3) at += 2;
                else at += (h & 0xfff) == 0xef ? 2 + (further(p, (uint32_t)(at - bank), h) >> 4) : 4;
            }
        } while (--n);
        for (;;) {
            h = half(at);
            if ((h & 3) == 2) break;
            if ((h & 3) == 1) {
                if (h >> 13 < 5) break;
            } else if ((h & 127) != 0x63 && (h & 0xfff) != 0x6f) break;
            at += (h & 3) == 1 ? 2 : 4;
        }
        if (!by_key && at >= to) return true;
    }
}

enum { BY_KEY, BY_BANK, BY_FUNCTION };

__attribute__((always_inline)) static inline BartfileWalk seek(const BartfileProgram *p, const int by, const uint32_t value)
{
    const BartfilePoint *c = p->point;
    for (uint32_t n = p->npoint; n > 1;) {
        const uint32_t half = n / 2;
        const BartfilePoint *m = c + half;
        if ((by == BY_KEY ? m->key : by == BY_BANK ? m->bank : (uint32_t)(m->function << 4 | m->function_low)) <= value) c = m;
        n -= half;
    }
    const uint8_t *const end = p->stream[BARTFILE_STARTS + 1], *starts = p->stream[BARTFILE_STARTS] + c->starts;
    const BartfileStep *s = p->step + (c->more << 12 | c->first), *const last = p->step + (c + 1 < p->point + p->npoint ? c[1].more << 12 | c[1].first : p->nstep);
    uint32_t next = c->left, functions = c->function << 4 | c->function_low, most = ALWAYS;
    if (by == BY_FUNCTION) {
        const uint8_t *m = starts;
        uint32_t f = functions, to = next;
        while (f <= value && m < end) {
            f += take(&m) >> 1 & 1;
            take(&m);
            const uint8_t *k = m;
            most = to;
            to += m < end ? take(&k) >> 2 : 0;
        }
        if (f <= value) most = ALWAYS;
        else if (most == (uint32_t)ALWAYS) most = 0;
    }
    const uint32_t reach = by == BY_FUNCTION ? most : by == BY_BANK ? value - c->bank : value > c->key ? value - c->key : 0;
    const uint32_t limit = by == BY_FUNCTION ? most : reach >> 16 ? (uint32_t)ALWAYS : reach << 16 | 0xffff;
    uint32_t far = 0, deep = 0, over = 0, inner = 0, count = 0;
    for (; s < last; s++) {
        const uint32_t d = *s, to = far + (d & 0x00ff007f), down = deep + (d >> 8 & 0x00ff000f);
        if ((by == BY_KEY ? to : by == BY_BANK ? down : down & 0xffff) > limit) break;
        far = to;
        deep = down;
        over += d >> 12 & 15;
        count++;
        inner = d & 128 ? *++s : 0;
    }
    const uint32_t block = deep & 0xffff, before = inner ? block : block + 1, key = c->key + (far >> 16) + inner, at = c->bank + (deep >> 16);
    const uint32_t lengths = c->lengths + (far & 0xffff), insn = c->insn + over + count * (p->stride - EARLY) - block;
    while (next < before) {
        const uint32_t mark = take(&starts);
        take(&starts);
        functions += mark >> 1 & 1;
        if (starts >= end) {
            next = NEVER + block;
            break;
        }
        const uint8_t *k = starts;
        next += take(&k) >> 2;
    }
    BartfileWalk w = { .key = key, .bank = 2 * at, .insn = insn, .functions = functions, .left = next - block > NEVER ? NEVER : next - block, .lengths = stream(p, BARTFILE_LENGTHS, 0) };
    w.starts = (Stream){ .at = starts, .end = end };
    w.lengths.n = lengths;
    return w;
}

BartfileWalk bartfile_dos_walk(const BartfileProgram *p)
{
    return (BartfileWalk){ .bank = p->word[BARTFILE_CODE], .starts = stream(p, BARTFILE_STARTS, 0), .lengths = stream(p, BARTFILE_LENGTHS, 0) };
}

static uint32_t nears(const BartfileProgram *p) { return ((p->word[BARTFILE_STUBS] - p->word[BARTFILE_BODIES]) >> NEAR) + 1; }

static bool index_streams(BartfileProgram *p)
{
    const uint32_t bodies = p->word[BARTFILE_BODIES], stubs = p->word[BARTFILE_STUBS];
    const uint8_t *lengths = p->stream[BARTFILE_BODY_LENGTHS];
    BartfileBody *run = p->body;
    p->nrun = 0;
    uint32_t at = 0, constants = 0;
    Stream s = stream(p, BARTFILE_BODY_SIZES, 0), c = stream(p, BARTFILE_BODY_CONSTANTS, 0);
    for (uint32_t n = 0, next = number(&c); n < p->nbody; n++) {
        for (; n == next && c.at < c.end; constants++) next += number(&c);
        const unsigned now = (constants + 1) << 5 | (lengths[n / 2] >> n % 2 * 4 & 15);
        const uint32_t end = (at += number(&s)) / 2;
        if (s.bad || c.bad || n >= next || constants > BARTFILE_CONSTANTS || p->nrun > 255 || end >> 16) return false;
        if (run && p->nrun && run[p->nrun - 1].what == now) run[p->nrun - 1].end = (uint16_t)end;
        else if (run) run[p->nrun++] = (BartfileBody){ (uint16_t)end, (uint8_t)now };
        else p->nrun += !n || now != p->slot[0];
        if (!run) p->slot[0] = (uint8_t)now;
        if (n + 1 == p->nbody && (n + 1 != next || c.at != c.end)) return false;
    }
    if (at != stubs - bodies) return false;
    for (uint32_t i = 0, k = 0; run && i < nears(p); i++) {
        while (k + 1 < p->nrun && run[k].end <= i << (NEAR - 1)) k++;
        p->near[i] = (uint8_t)k;
    }
    static const uint8_t call[] = { [CHECK] = BARTFILE_CHECK, [GUARD] = BARTFILE_GUARD, [INTERP] = BARTFILE_INTERP };
    for (uint32_t i = 0; run && i < BARTFILE_SLOTS; i++) {
        const uint32_t to = cle_u32(p->bank + BARTFILE_JUMPS + i * 4) - BARTFILE_ADDRESS;
        p->slot[i] = (uint8_t)what(p, to);
        for (int k = 0; k < 3; k++) if (to == p->word[call[k]]) p->calls[k] = 0xa002 | i << 2;
    }
    return true;
}

static void within(BartfileProgram *p, uint32_t from, uint32_t bytes)
{
    if (!bytes) return;
    if (from < p->low) p->low = from;
    if (from + bytes > p->high) p->high = from + bytes;
}

static bool owned(const BartfileProgram *p, const BartfileBlock *k, uint32_t bytes)
{
    const uint32_t n = bartfile_dos_segment(p, k->key) - p->dos.base;
    if (p->dos.kind == BARTFILE_PARAGRAPH) return bartfile_dos_place(p, k->key) < 0x100000;
    if (n >= p->head.nsegment) return false;
    const uint8_t *row = p->row + sizeof(BartfileRow) * n;
    return k->function >= cle_u32(row + 4) && k->function < (n + 1 < p->head.nsegment ? cle_u32(row + 12) : p->head.nfunction) &&
           (k->interpreted || bartfile_dos_offset(p, k->key) + bytes <= cle_u32(row));
}

typedef struct {
    BartfileWalk at;
    uint32_t steps, block, marks;
} Point;

static bool add_point(BartfileProgram *p, Point *last, const BartfileWalk *was, const BartfileWalk *now, const BartfileBlock *k, uint32_t block, uint32_t units)
{
    const uint32_t starts = (uint32_t)((k->inner ? was : now)->starts.at - p->stream[BARTFILE_STARTS]), over = units + EARLY - p->stride, key = k->inner ? p->last + 1 : k->key;
    const uint32_t running = was->key - key;
    const uint32_t far = key - last->at.key, deep = (was->bank - last->at.bank) / 2, lengths = was->lengths.n - last->at.lengths.n, blocks = block - last->block;
    const bool fits = p->npoint && last->steps + 1 + k->inner < STEPS && starts - last->marks <= MARKS && far < 256 && deep < 256 && lengths < 128 && blocks < 16 && over < 16 &&
                      (!k->inner || running);
    if (k->inner && (!running || (!fits && units < FAR * p->stride))) return true;
    last->at = *was;
    last->at.key = key;
    last->block = block;
    last->steps = (fits ? last->steps + 1 : 0) + k->inner;
    if (fits) {
        if (p->step) {
            p->step[p->nstep] = lengths | (uint32_t)k->inner << 7 | blocks << 8 | over << 12 | far << 16 | deep << 24;
            if (k->inner) p->step[p->nstep + 1] = running;
        }
        p->nstep += 1 + k->inner;
        return true;
    }
    last->marks = starts;
    if (p->nstep >> 20 || was->lengths.n >> 20 || starts >> 24) return false;
    const uint32_t functions = (k->inner ? was : now)->functions, left = k->inner ? 0 : now->left == NEVER ? NEVER : now->left + 1;
    if (p->point) p->point[p->npoint] = (BartfilePoint){ .key = key, .bank = was->bank / 2, .first = p->nstep & 0xfff, .more = p->nstep >> 12, .insn = was->insn - (k->inner ? p->stride - EARLY : 0),
                                                         .lengths = was->lengths.n, .left = left, .starts = starts, .function = functions >> 4, .function_low = functions & 15 };
    p->npoint++;
    if (!k->inner) return true;
    if (p->step) {
        p->step[p->nstep] = 128;
        p->step[p->nstep + 1] = running;
    }
    p->nstep += 2;
    return true;
}

static bool due(const BartfileProgram *p, const Point *last, const BartfileWalk *now, uint32_t block, uint32_t units, uint32_t next)
{
    return units >= p->stride || (units + EARLY >= p->stride && (next >= p->stride + EARLY || block + 1 - last->block > 15 || now->key - last->at.key > 255 ||
                                                                (now->bank - last->at.bank) / 2 > 255 || now->lengths.n - last->at.lengths.n > 127));
}

static bool index_blocks(BartfileProgram *p)
{
    p->nentry = p->npoint = p->nstep = 0;
    BartfileWalk w = bartfile_dos_walk(p);
    Point point = { 0 };
    Stream s = w.starts;
    uint32_t n = 0, units = 0, last = 0;
    bool wrapped = false;
    const uint32_t first = number(&s) >> 2;
    if (first != 1) return false;
    for (;;) {
        const BartfileWalk was = w;
        BartfileBlock k;
        if (!bartfile_dos_next(p, &w, &k)) break;
        if (!k.inner) {
            if (p->nentry++ && k.key <= last) return false;
            p->last = last = k.key;
            if (!owned(p, &k, w.bytes)) return false;
            if (bartfile_dos_built(p, k.key)) p->built = k.bank;
            else if (!k.interpreted) within(p, bartfile_dos_place(p, k.key), w.bytes);
        }
        if (!n || wrapped || due(p, &point, &w, n, units, units + 1 + w.insn - was.insn)) {
            const uint32_t before = p->nstep + p->npoint;
            if (!add_point(p, &point, &was, &w, &k, n, units)) return false;
            if (before != p->nstep + p->npoint) units = 0;
            else if (wrapped) return false;
        }
        wrapped = bartfile_dos_offset(p, k.key) + w.bytes > offsets(p);
        units += 1 + w.insn - was.insn;
        n++;
    }
    return !w.bad && w.bank == p->word[BARTFILE_BODIES] && n == p->dos.nblock && w.insn == p->dos.ninsn && w.functions == p->head.nfunction &&
           w.starts.at == w.starts.end;
}

static bool index_ranges(BartfileProgram *p)
{
    Stream s = stream(p, BARTFILE_COVERS, 0);
    for (uint32_t f = 0, last = 0, n; s.at < s.end; p->ncover++) {
        n = p->ncover;
        if (n % BARTFILE_COVER_STRIDE == 0) p->cover[n / BARTFILE_COVER_STRIDE] = (BartfileMark){ f, (uint32_t)(s.at - p->stream[BARTFILE_COVERS]) };
        const uint32_t apart = number(&s), from = number(&s), bytes = number(&s);
        f += apart;
        if (s.bad || f >= p->head.nfunction || !bytes || (n && !apart && from < last) || from + bytes < from) return false;
        last = from;
        within(p, from, bytes);
    }
    s = stream(p, BARTFILE_LIVE, 0);
    for (uint32_t at = 0; s.at < s.end; p->nlive++) {
        if (p->nlive % BARTFILE_LIVE_STRIDE == 0) p->live[p->nlive / BARTFILE_LIVE_STRIDE] = (BartfileMark){ at, (uint32_t)(s.at - p->stream[BARTFILE_LIVE]) };
        const uint32_t from = at + number(&s), bytes = number(&s);
        if (s.bad || !bytes || from < at || from + bytes < from) return false;
        at = from + bytes;
    }
    uint32_t at = 0;
    uint64_t size = 0;
    for (uint32_t i = 0; i < p->head.nsegment; i++) size += cle_u32(p->row + sizeof(BartfileRow) * i);
    Stream t = stream(p, BARTFILE_TARGETS, 0);
    const bool flat = p->dos.kind >= BARTFILE_FLAT;
    for (uint32_t i = 0; flat && i < p->head.nsegment; i++) {
        const uint32_t count = number(&t);
        if (count > BARTFILE_OBJECTS) return false;
        for (uint32_t k = 0; k < count; k++) {
            const uint32_t object = number(&t), place = number(&t);
            number(&t);
            if (object >= BARTFILE_OBJECTS || place + 4 > size) return false;
        }
    }
    for (s = stream(p, BARTFILE_FIXUPS, 0); s.at < s.end; p->nfixup++) {
        if (p->nfixup % BARTFILE_FIXUP_STRIDE == 0) p->fixup[p->nfixup / BARTFILE_FIXUP_STRIDE] = (BartfileMark){ at, (uint32_t)(s.at - p->stream[BARTFILE_FIXUPS]) };
        const uint32_t apart = number(&s) / (flat ? BARTFILE_OBJECTS : 1);
        at += apart;
        if (s.bad || (p->nfixup && !apart) || at < apart) return false;
        if (!flat && p->head.nsegment > 1 && number(&t) >= p->head.nsegment) return false;
    }
    return !t.bad && t.at == t.end && p->high <= size;
}

static uint32_t numbers(const BartfileProgram *p, BartfileStream which)
{
    uint32_t n = 0;
    for (const uint8_t *b = p->stream[which]; b < p->stream[which + 1]; b++) n += *b < 128;
    return n;
}

const char *bartfile_dos_read(const uint8_t *data, size_t size, BartfileProgram *p)
{
    BartfileHeader h;
    if (size < sizeof h) return "too short";
    memcpy(&h, data, sizeof h);
    p->stride = 0;
    return bartfile_dos_join(data, h.bank > size ? data : data + size - h.bank, size, p);
}

const char *bartfile_dos_join(const uint8_t *data, const uint8_t *bank, size_t size, BartfileProgram *p)
{
    const uint32_t known = p->stride;
    memset(p, 0, sizeof *p);
    if (size < sizeof p->head + sizeof p->dos) return "too short";
    memcpy(&p->head, data, sizeof p->head);
    const BartfileHeader *h = &p->head;
    if (h->magic != BARTFILE_MAGIC || h->format != BARTFILE_FORMAT) return "not a Bartfile of this format";
    if (h->size != size || h->bank > size - sizeof *h || cle_crc32(cle_crc32(0, data + BARTFILE_CRC_START, size - h->bank - BARTFILE_CRC_START), bank, h->bank) != h->crc) return "checksum differs";
    if (h->ncover || h->nslot || h->flat32 || h->address != BARTFILE_ADDRESS) return "a Bartfile of the C back end";
    memcpy(&p->dos, data + sizeof *h, sizeof p->dos);
    p->timer_clock = p->dos.kind & BARTFILE_TIMER_CLOCK;
    p->dos.kind &= ~(uint32_t)BARTFILE_TIMER_CLOCK;
    if (p->dos.kind >= BARTFILE_KINDS) return "the address kind is not known";
    if (!h->nsegment || h->nsegment >= 0x1000 || (p->dos.kind == BARTFILE_PARAGRAPH && h->nsegment != 1)) return "the segments do not fit";
    if (p->dos.kind != BARTFILE_PARAGRAPH && p->dos.base != 1) return "the first segment is not 1";
    uint64_t total = sizeof *h + sizeof p->dos + sizeof(BartfileRow) * (uint64_t)h->nsegment + 4 * (uint64_t)h->nfunction;
    for (int i = 0; i < BARTFILE_STREAMS; i++) total += p->dos.stream[i];
    if (total + (total & 1) + h->bank != size || h->bank < BARTFILE_JUMPS + 1024 || !h->nfunction || p->dos.nblock > h->bank || p->dos.stream[BARTFILE_EXPECTED] != (p->dos.ninsn + 7) / 8)
        return "sizes do not fit the file";
    p->row = data + sizeof *h + sizeof p->dos;
    for (uint32_t i = 0, last = 0; i < h->nsegment; i++) {
        const uint32_t bytes = cle_u32(p->row + sizeof(BartfileRow) * i), function = cle_u32(p->row + sizeof(BartfileRow) * i + 4);
        if (bytes > (p->dos.kind == BARTFILE_PARAGRAPH ? 0x110000 : offsets(p) + 1) || (i ? function < last : function) || function > h->nfunction) return "the segments do not fit";
        last = function;
    }
    p->crc = p->row + sizeof(BartfileRow) * h->nsegment;
    p->bank = bank;
    p->stream[0] = p->crc + 4 * (size_t)h->nfunction;
    for (int i = 0; i < BARTFILE_STREAMS; i++) p->stream[i + 1] = p->stream[i] + p->dos.stream[i];
    for (int i = 0; i < BARTFILE_WORDS; i++) {
        p->word[i] = cle_u32(p->bank + 4 * i) - BARTFILE_ADDRESS;
        if (p->word[i] >= h->bank) return "sizes do not fit the file";
    }
    p->nbody = numbers(p, BARTFILE_BODY_SIZES);
    const uint32_t bodies = p->word[BARTFILE_BODIES], stubs = p->word[BARTFILE_STUBS];
    if (p->dos.stream[BARTFILE_BODY_LENGTHS] != (p->nbody + 1) / 2 || stubs < bodies + 2 * p->nbody || (stubs - bodies) & 1 || stubs - bodies >= 0x20000)
        return "the sizes of the shared routines do not fit";
    if (h->nfunction >= FUNCTIONS || p->dos.ninsn >= INSTRUCTIONS || h->bank > BANK) return "too large for the address map";
    const uint32_t nfixup = numbers(p, BARTFILE_FIXUPS) / BARTFILE_FIXUP_STRIDE + 1, ncover = numbers(p, BARTFILE_COVERS) / 3 / BARTFILE_COVER_STRIDE + 1,
                   nlive = numbers(p, BARTFILE_LIVE) / 2 / BARTFILE_LIVE_STRIDE + 1;
    p->slot = calloc(BARTFILE_SLOTS + nears(p), sizeof *p->slot);
    p->fixup = calloc(nfixup, sizeof *p->fixup);
    p->cover = calloc(ncover, sizeof *p->cover);
    p->live = calloc(nlive, sizeof *p->live);
    p->unit = calloc(BARTFILE_ADDRESSES, sizeof *p->unit);
    p->gap = calloc(BARTFILE_GAPS, sizeof *p->gap);
    if (!p->slot || !p->fixup || !p->cover || !p->live || !p->unit || !p->gap) return "out of memory";
    p->near = p->slot + BARTFILE_SLOTS;
    p->low = p->built = 0xffffffff;
    if (!index_streams(p)) return "the sizes of the shared routines do not fit";
    if (!(p->body = calloc(p->nrun + !p->nrun, sizeof *p->body))) return "out of memory";
    index_streams(p);
    const uint32_t fixed = (uint32_t)(BARTFILE_SLOTS + nears(p) + (p->nrun + !p->nrun) * sizeof *p->body + nfixup * sizeof *p->fixup + ncover * sizeof *p->cover + nlive * sizeof *p->live +
                                      BARTFILE_ADDRESSES * sizeof *p->unit + BARTFILE_GAPS * sizeof *p->gap);
    const uint32_t most = (p->dos.nblock * 40 + p->dos.ninsn * 8 + 4 * (h->nfunction + p->dos.stream[BARTFILE_FIXUPS])) / BARTFILE_SMALLER, set = BARTFILE_WAYS * sizeof *p->entry;
    p->stride = BARTFILE_STRIDE_MOST;
    if (!index_blocks(p)) return "the address map does not fit";
    const uint32_t smallest = (uint32_t)(p->npoint * sizeof *p->point + p->nstep * sizeof *p->step);
    for (p->sets = SETS_LEAST; p->sets < SETS && (BARTFILE_ANSWERS ? p->sets * BARTFILE_ANSWERS < p->nentry : fixed + smallest + 2 * p->sets * set <= most);) p->sets *= 2;
    const uint32_t kept = (BARTFILE_ANSWERS ? SETS_LEAST : p->sets) * set, room = most > fixed + 2 * kept ? most - fixed - kept : kept;
    uint32_t best = 0, least = ALWAYS;
    for (p->stride = known ? known : BARTFILE_STRIDE;;) {
        if (!index_blocks(p)) return "the address map does not fit";
        const uint32_t size = (uint32_t)(p->npoint * sizeof *p->point + p->nstep * sizeof *p->step);
        if (size < least) {
            least = size;
            best = p->stride;
        }
        if (known || size <= room || p->stride >= BARTFILE_STRIDE_MOST) break;
        p->stride += 1 + p->stride * (size - room) / (2 * room);
    }
    if (p->stride != best) {
        p->stride = best;
        index_blocks(p);
    }
    p->point = calloc(p->npoint, sizeof *p->point);
    p->step = calloc(p->nstep + 1, sizeof *p->step);
    if (!p->point || !p->step) return "out of memory";
    index_blocks(p);
    p->bytes = least + fixed;
    if (!(p->entry = calloc(p->sets * BARTFILE_WAYS, sizeof *p->entry))) return "out of memory";
    p->bytes += p->sets * set;
    if (!index_ranges(p)) return "the ranges do not fit";
    return NULL;
}

void bartfile_dos_free(BartfileProgram *p)
{
    free(p->slot);
    free(p->body);
    free(p->point);
    free(p->step);
    free(p->fixup);
    free(p->cover);
    free(p->live);
    free(p->entry);
    free(p->unit);
    free(p->gap);
}

bool bartfile_dos_before(const BartfileProgram *p, uint32_t key, BartfileBlock *out)
{
    BartfileWalk w = seek(p, BY_KEY, key);
    if (w.functions && !w.left) {
        BartfileWalk ahead = w;
        BartfileBlock k;
        if (bartfile_dos_next(p, &ahead, &k) && k.inner) w = seek(p, BY_FUNCTION, w.functions - 1);
    }
    bool found = false;
    for (BartfileBlock k; bartfile_dos_next(p, &w, &k);) {
        if (k.inner) continue;
        if (k.key > key) break;
        *out = k;
        found = true;
        if (k.key == key) break;
    }
    return found;
}

bool bartfile_dos_find(const BartfileProgram *p, uint32_t key, BartfileBlock *out)
{
    BartfileWalk w = seek(p, BY_KEY, key);
    Place at;
    Head how;
    if (!skip(p, &w, true, key, &at)) return false;
    *out = (BartfileBlock){ .key = at.key, .bank = at.bank, .function = at.function };
    Stream s = stream(p, BARTFILE_LENGTHS, 0);
    s.n = at.lengths;
    head(p, &at.bank, &how, &s);
    out->interpreted = how.interpreted;
    out->checked = how.checked;
    out->counted = how.counted;
    return true;
}

int bartfile_dos_ip(const BartfileProgram *p, uint32_t bank, uint32_t *steps)
{
    if (bank <= p->word[BARTFILE_CODE] || bank > p->word[BARTFILE_BODIES]) return -1;
    BartfileWalk w = seek(p, BY_BANK, (bank - 1) / 2);
    Place at;
    skip(p, &w, false, bank, &at);
    if (steps) *steps = at.counted ? at.left : at.inner;
    return (int)bartfile_dos_offset(p, at.key);
}

bool bartfile_dos_entry(const BartfileProgram *p, uint32_t key, uint32_t *bank, uint32_t *function)
{
    BartfileEntry *e = &p->entry[((key ^ key >> 7 ^ key >> 16) & (p->sets - 1)) * BARTFILE_WAYS];
    int i = 0;
    while (i < BARTFILE_WAYS && !(e[i].key == key >> 3 && e[i].bank)) i++;
    if (i == BARTFILE_WAYS) {
        BartfileGap *g = p->gap;
        int k = 0;
        while (k < BARTFILE_GAPS && key - g[k].from >= g[k].to - g[k].from) k++;
        *bank = k < BARTFILE_GAPS ? g[k].to : 0;
        *function = k < BARTFILE_GAPS ? g[k].from : key;
        if (*bank) return false;
        BartfileWalk w = seek(p, BY_KEY, key);
        Place b = { .key = ALWAYS };
        if (!skip(p, &w, true, key, &b)) {
            for (k = 0; k < BARTFILE_GAPS - 1 && g[k].to != b.key;) k++;
            for (; k; k--) g[k] = g[k - 1];
            g[0] = (BartfileGap){ key, *bank = b.key };
            return false;
        }
        for (i = BARTFILE_WAYS - 1; i; i--) e[i] = e[i - 1];
        e[0] = (BartfileEntry){ .key = key >> 3, .bank = b.bank / 2, .low = b.function & 7, .high = b.function >> 3 };
    }
    *bank = 2 * e[i].bank;
    *function = (uint32_t)e[i].high << 3 | e[i].low;
    return true;
}

int bartfile_dos_unit(const BartfileProgram *p, uint32_t bank, uint32_t *steps)
{
    BartfileUnit *u = &p->unit[(bank >> 1 ^ bank >> 8) & (BARTFILE_ADDRESSES - 1)];
    if (u->bank != bank || !bank) {
        const int ip = bartfile_dos_ip(p, bank, steps);
        if (ip < 0 || *steps > 0xfff) return ip;
        *u = (BartfileUnit){ .bank = bank, .ip = (uint32_t)ip, .steps = *steps };
    }
    *steps = u->steps;
    return u->ip;
}

static void block_range(BartfileRanges *r)
{
    r->have[0] = false;
    for (BartfileBlock k; !r->have[0] && bartfile_dos_next(r->p, &r->walk, &k) && k.function <= r->function;) {
        if (k.function < r->function || k.inner || k.interpreted || bartfile_dos_built(r->p, k.key)) continue;
        r->from[0] = bartfile_dos_place(r->p, k.key);
        r->to[0] = r->from[0] + r->walk.bytes;
        r->have[0] = true;
    }
}

static void cover_range(BartfileRanges *r)
{
    r->have[1] = false;
    while (r->cover.at < r->cover.end && r->covering <= r->function && !r->have[1]) {
        r->covering += number(&r->cover);
        const uint32_t from = number(&r->cover), bytes = number(&r->cover);
        if (r->covering != r->function) continue;
        r->from[1] = from;
        r->to[1] = from + bytes;
        r->have[1] = true;
    }
}

static void next_hole(BartfileRanges *r)
{
    const uint32_t from = r->hole[1] + number(&r->live);
    r->hole[0] = r->live.bad ? ALWAYS : from;
    r->hole[1] = r->live.bad ? ALWAYS : from + number(&r->live);
}

static void find_hole(BartfileRanges *r, uint32_t from)
{
    uint32_t a = 0, b = r->p->nlive ? (r->p->nlive - 1) / BARTFILE_LIVE_STRIDE : 0;
    while (a < b) {
        const uint32_t m = (a + b + 1) / 2;
        if (r->p->live[m].value <= from) a = m;
        else b = m - 1;
    }
    r->live = stream(r->p, BARTFILE_LIVE, r->p->live[a].offset);
    r->hole[1] = r->p->live[a].value;
    do next_hole(r);
    while (r->hole[1] <= from);
}

bool bartfile_dos_live(const BartfileProgram *p, uint32_t from, uint32_t to)
{
    if (!p->nlive) return false;
    BartfileRanges r = { .p = p };
    find_hole(&r, from);
    return from >= r.hole[0] && to <= r.hole[1] && !r.live.bad;
}

BartfileRanges bartfile_dos_ranges(const BartfileProgram *p, uint32_t function)
{
    uint32_t cover = 0;
    while ((cover + 1) * BARTFILE_COVER_STRIDE < p->ncover && p->cover[cover + 1].value < function) cover++;
    BartfileRanges r = { .p = p, .walk = seek(p, BY_FUNCTION, function), .cover = stream(p, BARTFILE_COVERS, p->cover[cover].offset), .function = function, .covering = p->cover[cover].value };
    block_range(&r);
    cover_range(&r);
    return r;
}

static bool whole_range(BartfileRanges *r, uint32_t *from, uint32_t *bytes)
{
    if (!r->have[0] && !r->have[1]) return false;
    int next = !r->have[0] || (r->have[1] && r->from[1] < r->from[0]);
    uint32_t to = *from = r->from[next];
    for (;;) {
        if (r->to[next] > to) to = r->to[next];
        if (next) cover_range(r);
        else block_range(r);
        for (next = 0; next < 2 && !(r->have[next] && r->from[next] <= to); next++);
        if (next == 2) break;
    }
    *bytes = to - *from;
    return true;
}

bool bartfile_dos_range(BartfileRanges *r, uint32_t *from, uint32_t *bytes)
{
    for (;;) {
        if (r->rest == r->end) {
            uint32_t n;
            if (!whole_range(r, &r->rest, &n)) return false;
            r->end = r->rest + n;
            if (!r->p->nlive) {
                *from = r->rest;
                *bytes = n;
                r->rest = r->end;
                return true;
            }
            find_hole(r, r->rest);
        }
        *from = r->rest;
        *bytes = (r->hole[0] < r->end ? r->hole[0] : r->end) - r->rest;
        if (r->hole[0] >= r->end) r->rest = r->end;
        else {
            if (r->hole[0] < r->rest) *bytes = 0;
            r->rest = r->hole[1] < r->end ? r->hole[1] : r->end;
            next_hole(r);
        }
        if (*bytes) return true;
    }
}

uint32_t bartfile_dos_fixup(const BartfileProgram *p, uint32_t from, BartfileReader *out)
{
    uint32_t a = 0, b = p->nfixup ? (p->nfixup - 1) / BARTFILE_FIXUP_STRIDE : 0;
    while (a < b) {
        const uint32_t m = (a + b + 1) / 2;
        if (p->fixup[m].value < from) a = m;
        else b = m - 1;
    }
    *out = stream(p, BARTFILE_FIXUPS, p->fixup[a].offset);
    out->flat = p->dos.kind >= BARTFILE_FLAT;
    return p->fixup[a].value;
}

bool bartfile_dos_fixups(BartfileReader *r, uint32_t *at)
{
    if (r->at >= r->end) return false;
    const uint32_t v = number(r);
    r->n = r->flat ? v % BARTFILE_OBJECTS : 0;
    *at += r->flat ? v / BARTFILE_OBJECTS : v;
    return true;
}

uint32_t bartfile_dos_sum(const BartfileProgram *p, uint32_t crc, uint32_t at, uint32_t bytes, const uint8_t *program, const uint32_t *moved)
{
    const uint32_t end = at + bytes, width = p->dos.kind >= BARTFILE_FLAT ? 4 : 2;
    BartfileReader r;
    if (!p->nfixup) return cle_crc32(crc, program + at, bytes);
    for (uint32_t f = bartfile_dos_fixup(p, at < width ? 0 : at - width + 1, &r); bartfile_dos_fixups(&r, &f) && f < end;) {
        if (f + width <= at) continue;
        uint32_t value = 0;
        uint8_t part[4];
        for (uint32_t i = 0; i < width; i++) value |= (uint32_t)program[f + i] << 8 * i;
        value -= moved[r.n];
        for (uint32_t i = 0; i < width; i++) part[i] = (uint8_t)(value >> 8 * i);
        const uint32_t from = at > f ? at - f : 0, to = end < f + width ? end - f : width;
        if (f > at) crc = cle_crc32(crc, program + at, f - at);
        crc = cle_crc32(crc, part + from, to - from);
        at = f + to;
    }
    return cle_crc32(crc, program + at, end - at);
}

uint32_t bartfile_dos_split(const BartfileProgram *p, uint32_t at)
{
    BartfileReader r;
    if (!p->nfixup || at < 4) return 0;
    for (uint32_t f = bartfile_dos_fixup(p, at - 3, &r); bartfile_dos_fixups(&r, &f) && f < at;)
        if (f + 4 > at) return at - f;
    return 0;
}

bool bartfile_dos_anchor(const BartfileProgram *p, uint32_t segment, uint32_t object, uint32_t *at, uint32_t *value)
{
    Stream s = stream(p, BARTFILE_TARGETS, 0);
    bool found = false;
    for (uint32_t i = 0; i <= segment; i++)
        for (uint32_t count = number(&s); count; count--) {
            const uint32_t which = number(&s), place = number(&s), addend = number(&s);
            if (i != segment || which != object) continue;
            *at = place;
            *value = addend;
            found = true;
        }
    return found;
}

uint32_t bartfile_dos_crc(const BartfileProgram *p, uint32_t function) { return cle_u32(p->crc + 4 * function); }

bool bartfile_dos_same(const BartfileProgram *p, uint32_t function, const uint8_t *program, uint32_t size, const uint32_t *moved)
{
    uint32_t crc = 0, from, bytes;
    if (function >= p->head.nfunction) return false;
    for (BartfileRanges r = bartfile_dos_ranges(p, function); bartfile_dos_range(&r, &from, &bytes);) {
        if (from + bytes > size || from + bytes < from) return false;
        crc = bartfile_dos_sum(p, crc, from, bytes, program, moved);
    }
    return crc == bartfile_dos_crc(p, function);
}
