#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bartfile-arena.h"
#include "cle.h"
#include "file.h"

typedef BartfileReader Stream;
typedef struct { uint32_t to, size; } Call;
typedef struct { uint32_t bank, ip; } Unit;
typedef struct { uint32_t function, from, bytes; } Range;
typedef struct {
    BartfileProgram file;
    BartfileBlock *block;
    Unit *unit;
    Range *range;
    uint32_t nblock, nunit, nrange, *first;
} Tables;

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

static uint32_t half(const BartfileProgram *p, uint32_t at) { return at + 2 <= p->head.bank ? p->bank[at] | (uint32_t)p->bank[at + 1] << 8 : 0; }
static uint32_t word(const BartfileProgram *p, uint32_t at) { return half(p, at) | half(p, at + 2) << 16; }

static Call called(const BartfileProgram *p, uint32_t at)
{
    const uint32_t w = half(p, at), v = word(p, at);
    if ((w & 3) != 3) return (Call){ (w & 0xfc03) == 0xa002 ? word(p, BARTFILE_JUMPS + (w >> 2 & 255) * 4) - BARTFILE_ADDRESS : 0, 2 };
    if ((v & 0xfff) != 0xef) return (Call){ 0, 4 };
    return (Call){ at + ((v >> 31 ? 0xfff00000 : 0) | (v & 0xff000) | (v >> 9 & 0x800) | (v >> 20 & 0x7fe)), 4 };
}

static uint32_t branches(const BartfileProgram *p, uint32_t at)
{
    while (at < p->word[BARTFILE_BODIES]) {
        const uint32_t w = half(p, at), form = w & 0xe003;
        if (form == 0xa001 || form == 0xc001 || form == 0xe001) at += 2;
        else if ((w & 127) == 0x63 || (w & 0xfff) == 0x6f) at += 4;
        else break;
    }
    return at;
}

static int by_start(const void *a, const void *b)
{
    const Range *x = a, *y = b;
    if (x->function != y->function) return x->function < y->function ? -1 : 1;
    return x->from < y->from ? -1 : x->from > y->from;
}

static void add_range(Tables *t, uint32_t function, uint32_t from, uint32_t bytes)
{
    t->range[t->nrange++] = (Range){ function, from, bytes };
}

static void merge_ranges(Tables *t)
{
    uint32_t kept = 0;
    qsort(t->range, t->nrange, sizeof *t->range, by_start);
    for (uint32_t i = 0; i < t->nrange; i++) {
        Range *last = kept ? &t->range[kept - 1] : NULL;
        const Range r = t->range[i];
        if (last && last->function == r.function && r.from <= last->from + last->bytes) {
            if (r.from + r.bytes > last->from + last->bytes) last->bytes = r.from + r.bytes - last->from;
        } else t->range[kept++] = r;
    }
    t->nrange = kept;
}

static void leave_out(Tables *t, Stream *live)
{
    const uint32_t most = (uint32_t)(live->end - live->at) / 2;
    Range *hole = calloc((size_t)most + 1, sizeof *hole), *whole = t->range;
    const uint32_t nwhole = t->nrange;
    uint32_t n = 0, at = 0;
    for (; live->at < live->end; n++) {
        hole[n].from = at + number(live);
        hole[n].bytes = number(live);
        at = hole[n].from + hole[n].bytes;
    }
    size_t room = (size_t)nwhole + 1;
    for (uint32_t i = 0; i < nwhole; i++)
        for (uint32_t k = 0; k < n; k++) room += hole[k].from < whole[i].from + whole[i].bytes && hole[k].from + hole[k].bytes > whole[i].from;
    t->range = calloc(room, sizeof *t->range);
    t->nrange = 0;
    for (uint32_t i = 0; i < nwhole; i++) {
        uint32_t from = whole[i].from;
        const uint32_t to = from + whole[i].bytes;
        for (uint32_t k = 0; k < n; k++) {
            if (hole[k].from + hole[k].bytes <= from || hole[k].from >= to) continue;
            if (hole[k].from > from) add_range(t, whole[i].function, from, hole[k].from - from);
            from = hole[k].from + hole[k].bytes;
        }
        if (from < to) add_range(t, whole[i].function, from, to - from);
    }
    free(whole);
    free(hole);
}

static uint32_t linear(const BartfileProgram *p, uint32_t key)
{
    if (p->dos.kind == BARTFILE_PARAGRAPH) return ((key >> 16) - p->dos.base) * 16 + (key & 0xffff);
    const unsigned bits = p->dos.kind >= BARTFILE_FLAT ? 20 : 16;
    uint32_t at = key & ((1u << bits) - 1);
    for (uint32_t i = p->dos.base; i < key >> bits; i++) at += cle_u32(p->row + 8 * (i - p->dos.base));
    return at;
}

static const char *expand(Tables *t, Stream *s)
{
    const BartfileProgram *p = &t->file;
    const uint32_t code = p->word[BARTFILE_CODE], bodies = p->word[BARTFILE_BODIES], stubs = p->word[BARTFILE_STUBS];
    const uint32_t nblock = p->dos.nblock, ninsn = p->dos.ninsn;
    const uint32_t mask = p->dos.kind >= BARTFILE_FLAT ? 0xfffff : 0xffff;
    uint32_t nbody = 0, constants[17] = { 0 }, nconstant = 0;
    for (const uint8_t *b = s[BARTFILE_BODY_SIZES].at; b < s[BARTFILE_BODY_SIZES].end; b++) nbody += *b < 128;
    uint32_t *body = calloc((size_t)nbody + 1, sizeof *body);
    t->nblock = nblock;
    t->first = calloc((size_t)nblock + 1, sizeof *t->first);
    t->block = calloc((size_t)nblock + 1, sizeof *t->block);
    t->unit = calloc((size_t)ninsn + nblock + 1, sizeof *t->unit);
    t->range = calloc((size_t)nblock + p->dos.stream[BARTFILE_COVERS] + 1, sizeof *t->range);
    body[0] = bodies;
    for (uint32_t i = 0; i < nbody; i++) body[i + 1] = body[i] + number(&s[BARTFILE_BODY_SIZES]);
    for (uint32_t n = 0; s[BARTFILE_BODY_CONSTANTS].at < s[BARTFILE_BODY_CONSTANTS].end && nconstant < 16;) {
        n += number(&s[BARTFILE_BODY_CONSTANTS]);
        if (n > nbody) break;
        constants[nconstant++] = body[n];
    }
    const char *why = body[nbody] != stubs || (nbody && (!nconstant || constants[nconstant - 1] != stubs)) ? "the sizes of the shared routines do not fit" : NULL;

    Stream *starts = &s[BARTFILE_STARTS], *other = &s[BARTFILE_LENGTHS];
    const uint8_t *expected = s[BARTFILE_EXPECTED].at, *usual = s[BARTFILE_BODY_LENGTHS].at;
    if ((size_t)(s[BARTFILE_EXPECTED].end - expected) != (ninsn + 7) / 8 || (size_t)(s[BARTFILE_BODY_LENGTHS].end - usual) != (nbody + 1) / 2)
        why = "the address map does not fit";
    uint32_t at = code, key = 0, insn = 0, functions = 0, marks = number(starts), next = (marks >> 2) - 1;
    for (uint32_t b = 0; b < nblock && !why; b++) {
        BartfileBlock *k = &t->block[b];
        if (b == next) {
            const uint32_t apart = number(starts);
            key += apart >> 1 ^ (apart & 1 ? 0xffffffff : 0);
            k->inner = marks & BARTFILE_INNER;
            functions += marks >> 1 & 1;
            if (starts->at < starts->end) {
                marks = number(starts);
                if (!(marks >> 2)) starts->bad = true;
                next += marks >> 2;
            } else next = nblock;
        }
        if (!functions || functions > p->head.nfunction) starts->bad = true;
        k->key = key;
        k->bank = at;
        k->function = functions - 1;
        t->first[b] = t->nunit;
        t->unit[t->nunit++] = (Unit){ at, key & mask };
        if (bartfile_marks_data(half(p, at))) at += 2;
        const Call first = called(p, at);
        if (first.to && (first.to == p->word[BARTFILE_CHECK] || first.to == p->word[BARTFILE_GUARD])) {
            k->checked = true;
            at += first.size + (first.to == p->word[BARTFILE_GUARD] ? 2 : 0);
        }
        uint32_t n = 1;
        const uint32_t start = at, w = half(p, at), v = word(p, at);
        if ((w & 0xef83) == (1 | 26 << 7)) {
            n = (w >> 12 & 1) * 32 - (w >> 2 & 31);
            at += 2;
        } else if ((v & 0xfffff) == (0x13 | 26 << 7 | 26 << 15)) {
            n = 0x1000 - (v >> 20);
            at += 4;
        } else k->interpreted = !k->inner && called(p, at).to == p->word[BARTFILE_INTERP];
        k->counted = !k->interpreted && at != start;
        if (n > ninsn - insn) why = "the address map does not fit";
        const uint32_t from = key & mask;
        uint32_t ip = from;
        for (uint32_t i = 0; i < n && !why; i++, insn++) {
            unsigned length = 0, count = 1;
            if (!(expected[insn / 8] >> insn % 8 & 1)) {
                unsigned part;
                count = 0;
                do count += part = nibble(other); while (part == 15);
                length = nibble(other);
            }
            t->unit[t->nunit++] = (Unit){ at, ip & mask };
            for (; count; count--) {
                const Call c = called(p, at);
                at += c.size;
                if (c.to < bodies || c.to >= stubs) continue;
                for (uint32_t e = 0; e < nconstant; e++) at += c.to >= constants[e] ? 2 : 0;
                if (length) continue;
                uint32_t lo = 0, hi = nbody - 1;
                while (lo < hi) {
                    const uint32_t m = (lo + hi + 1) / 2;
                    if (body[m] <= c.to) lo = m;
                    else hi = m - 1;
                }
                length = usual[lo / 2] >> lo % 2 * 4 & 15;
            }
            if (!length || at > bodies) why = "the address map does not fit";
            ip += length;
        }
        if (!k->interpreted && !k->inner && !bartfile_dos_built(p, key)) add_range(t, k->function, linear(p, key), ip - from);
        key = (key & ~mask) | (ip & mask);
        at = branches(p, at);
    }
    t->first[nblock] = t->nunit;
    free(body);
    if (!why && (at != bodies || insn != ninsn || functions != p->head.nfunction || starts->bad || other->bad)) why = "the address map does not fit";
    return why;
}

static const char *build(Tables *t, const uint8_t *data, size_t size)
{
    const char *why = bartfile_dos_read(data, size, &t->file);
    if (why) return why;
    Stream s[BARTFILE_STREAMS];
    uint32_t function = 0;
    for (int i = 0; i < BARTFILE_STREAMS; i++) s[i] = (Stream){ .at = t->file.stream[i], .end = t->file.stream[i + 1] };
    if ((why = expand(t, s))) return why;
    for (Stream *c = &s[BARTFILE_COVERS]; c->at < c->end;) {
        function += number(c);
        const uint32_t from = number(c), bytes = number(c);
        add_range(t, function, from, bytes);
    }
    merge_ranges(t);
    leave_out(t, &s[BARTFILE_LIVE]);
    return NULL;
}

static uint32_t same_blocks(const Tables *t, const BartfileProgram *p)
{
    BartfileWalk w = bartfile_dos_walk(p);
    uint32_t n = 0, bad = 0;
    for (BartfileBlock b; bartfile_dos_next(p, &w, &b); n++) {
        const BartfileBlock *k = &t->block[n];
        if (n >= t->nblock) return bad + 1;
        bad += b.key != k->key || b.bank != k->bank || b.function != k->function || b.inner != k->inner || b.interpreted != k->interpreted ||
               b.checked != k->checked || b.counted != k->counted;
    }
    return bad + (n != t->nblock);
}

static uint32_t same_keys(const Tables *t, const BartfileProgram *p, uint32_t *tried)
{
    uint32_t bad = 0, bank, function;
    BartfileBlock b;
    if (t->block[0].key) bad += bartfile_dos_entry(p, t->block[0].key - 1, &bank, &function) || bank != t->block[0].key;
    for (uint32_t i = 0; i < t->nblock; i++) {
        const BartfileBlock *k = &t->block[i];
        if (k->inner) continue;
        ++*tried;
        bad += !bartfile_dos_find(p, k->key, &b) || b.key != k->key || b.bank != k->bank || b.function != k->function;
        for (int again = 0; again < 2; again++) bad += !bartfile_dos_entry(p, k->key, &bank, &function) || bank != k->bank || function != k->function;
        uint32_t next = i + 1;
        while (next < t->nblock && t->block[next].inner) next++;
        for (uint32_t key = k->key + 1; key < k->key + 3 && (next == t->nblock || key < t->block[next].key); key++) {
            ++*tried;
            bad += bartfile_dos_find(p, key, &b) || !bartfile_dos_before(p, key, &b) || b.key != k->key || bartfile_dos_entry(p, key, &bank, &function) || bank != (next < t->nblock ? t->block[next].key : 0xffffffff);
        }
    }
    return bad;
}

static uint32_t same_addresses(const Tables *t, const BartfileProgram *p, uint32_t *tried)
{
    const uint32_t code = p->word[BARTFILE_CODE], bodies = p->word[BARTFILE_BODIES];
    uint32_t bad = 0, unit = 0, block = 0;
    for (uint32_t pc = code + 1; pc <= bodies; pc++, ++*tried) {
        while (unit + 1 < t->nunit && t->unit[unit + 1].bank < pc) unit++;
        while (block + 1 < t->nblock && t->first[block + 1] <= unit) block++;
        const uint32_t left = !t->block[block].counted ? t->block[block].inner : unit == t->first[block] ? 0 : t->first[block + 1] - unit;
        uint32_t got = 0;
        bad += bartfile_dos_ip(p, pc, &got) != (int)t->unit[unit].ip || got != left;
    }
    return bad + (bartfile_dos_ip(p, code, NULL) >= 0) + (bartfile_dos_ip(p, bodies + 1, NULL) >= 0);
}

static uint32_t same_ranges(const Tables *t, const BartfileProgram *p, uint32_t *tried)
{
    uint32_t bad = 0, i = 0, from, bytes;
    for (uint32_t f = 0; f < p->head.nfunction; f++)
        for (BartfileRanges r = bartfile_dos_ranges(p, f); bartfile_dos_range(&r, &from, &bytes); i++, ++*tried)
            bad += i >= t->nrange || t->range[i].function != f || t->range[i].from != from || t->range[i].bytes != bytes;
    return bad + (i != t->nrange);
}

static uint32_t reread(uint8_t *data, size_t size, const char *what)
{
    BartfileHeader *head = (BartfileHeader *)data;
    BartfileProgram p;
    const uint32_t was = head->crc;
    head->crc = cle_crc32(0, data + BARTFILE_CRC_START, size - BARTFILE_CRC_START);
    const bool taken = !bartfile_dos_read(data, size, &p);
    bartfile_dos_free(&p);
    head->crc = was;
    if (taken) printf("Accepted: %s\n", what);
    return taken;
}

static uint32_t change(uint8_t *data, size_t size, const void *field, uint32_t value, const char *what)
{
    uint32_t *at = (uint32_t *)(data + ((const uint8_t *)field - data)), was = *at;
    *at = value;
    const uint32_t bad = reread(data, size, what);
    *at = was;
    return bad;
}

static uint32_t malformed(uint8_t *data, size_t size, const BartfileProgram *p, const char *path)
{
    const uint8_t *const base = data + sizeof p->head + offsetof(BartfileDos, base), *const stubs = p->bank + 4 * BARTFILE_STUBS;
    uint32_t bad = change(data, size, base, 0xffffffff, "a key below the first segment") + change(data, size, p->row, 0xffffffff, "a segment of 4 GB");
    for (uint32_t i = 1; i < p->head.nsegment; i++) bad += change(data, size, p->row + sizeof(BartfileRow) * i + 4, p->head.nfunction + 1, "a segment behind the last function");
    uint8_t *const last = data + (p->stream[BARTFILE_BODY_SIZES + 1] - data) - 1;
    ++*last;
    bad += change(data, size, stubs, cle_u32(stubs) + 1, "shared routines of an odd size");
    --*last;
    BartfileHeader head = p->head;
    head.size = head.bank = 0xffffffff;
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(&head, sizeof head, 1, f) != 1 || fclose(f)) return bad + 1;
    static uint8_t memory[2 * ARENA_PAGE];
    BartfileProgram other = { .rooms = ARENA_PAGE };
    arena = memory;
    const char *why = arena_read(path, &other);
    remove(path);
    for (size_t i = ARENA_PAGE; i < sizeof memory; i++)
        if (memory[i]) {
            puts("Written behind the arena");
            return bad + 1;
        }
    return bad + !why;
}

int main(int argc, char **argv)
{
    static const char *const name[BARTFILE_STREAMS] = { "body lengths", "body sizes", "body constants", "expected", "lengths", "starts", "covers", "fixups", "targets" };
    size_t size;
    uint8_t *data = argc == 3 ? read_file(argv[1], &size) : NULL;
    Tables t = { 0 };
    const char *why = data ? build(&t, data, size) : "cannot read the Bartfile";
    if (why) {
        printf("%s\n", why);
        return 2;
    }
    const BartfileProgram *p = &t.file;
    uint32_t keys = 0, addresses = 0, ranges = 0, missed = 0;
    const uint32_t bad = same_blocks(&t, p) + same_keys(&t, p, &keys) + same_addresses(&t, p, &addresses) + same_ranges(&t, p, &ranges);
    printf("Blocks %u, key lookups %u, code address lookups %u, ranges %u, %u mismatches\n", (unsigned)t.nblock, (unsigned)keys, (unsigned)addresses, (unsigned)ranges, (unsigned)bad);
    const size_t expanded = (size_t)t.nblock * (sizeof *t.block + 4 + sizeof *t.range) + (size_t)t.nunit * sizeof *t.unit + 4 * (size_t)(p->head.nfunction + p->dos.stream[BARTFILE_FIXUPS]);
    printf("Index %u bytes, expanded tables %zu bytes, 1/%.0f\n", (unsigned)p->bytes, expanded, (double)expanded / p->bytes);
    for (int i = 0; i <= BARTFILE_COVERS; i++) {
        const uint32_t bytes = p->dos.stream[i], step = bytes > 200 ? bytes / 200 : 1;
        uint32_t tried = 0, refused = 0, differs = 0;
        for (uint32_t at = 0; at + 1 < bytes; at += step, tried++) {
            uint8_t *change = data + (p->stream[i] - data) + at;
            BartfileProgram other;
            uint32_t n = 0;
            *change ^= 1;
            BartfileHeader *head = (BartfileHeader *)data;
            const uint32_t was = head->crc;
            head->crc = cle_crc32(0, data + BARTFILE_CRC_START, size - BARTFILE_CRC_START);
            if (bartfile_dos_read(data, size, &other)) refused++;
            else if (same_ranges(&t, &other, &n) || same_blocks(&t, &other) || same_keys(&t, &other, &n) || same_addresses(&t, &other, &n)) differs++;
            bartfile_dos_free(&other);
            *change ^= 1;
            head->crc = was;
        }
        if (tried) printf("Changed %u bytes of %s: %u refused, %u answer differently, %u give the same answers\n", (unsigned)tried, name[i], (unsigned)refused, (unsigned)differs, (unsigned)(tried - refused - differs));
        missed += tried && !refused && !differs;
    }
    (void)arena_shift;
    missed += malformed(data, size, p, argv[2]);
    return bad != 0 || missed != 0;
}
