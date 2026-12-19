#include <stdbool.h>
#include "internal.h"

typedef struct {
    const uint8_t *data;
    size_t size, at;
    unsigned bits, remaining;
    bool truncated;
} Stream;

typedef struct {
    int16_t symbol[1 << 10];
} Table;

static unsigned byte(Stream *s)
{
    if (s->at >= s->size) { s->truncated = true; return 0; }
    return s->data[s->at++];
}

static unsigned word(Stream *s)
{
    unsigned low = byte(s);
    return low | byte(s) << 8;
}

static unsigned bit(Stream *s)
{
    unsigned value = s->bits & 1;
    s->bits >>= 1;
    if (!--s->remaining) {
        s->bits = word(s);
        s->remaining = 16;
    }
    return value;
}

static void clear(Table *table)
{
    for (size_t i = 0; i < sizeof table->symbol / sizeof *table->symbol; i++) table->symbol[i] = -1;
}

static void codes(Table *table, const char *patterns, unsigned first, unsigned count)
{
    clear(table);
    for (unsigned i = 0; i < count; i++) {
        unsigned node = 1;
        for (; *patterns && *patterns != ' '; patterns++) node = node * 2 + (*patterns == '1');
        patterns += *patterns == ' ';
        table->symbol[node] = (int16_t)(i + 1 < count ? first + i : 0);
    }
}

static void offsets(Table *table)
{
    static const struct { unsigned start, stop, width, value; } groups[] = {
        {1, 3, 4, 0}, {3, 7, 5, 4}, {7, 14, 6, 16}, {14, 32, 7, 46},
    };
    clear(table);
    table->symbol[3] = 0;
    for (size_t i = 0; i < sizeof groups / sizeof *groups; i++)
        for (unsigned symbol = groups[i].start; symbol < groups[i].stop; symbol++)
            table->symbol[(1u << groups[i].width) + groups[i].value + symbol - groups[i].start] = (int16_t)symbol;
}

static unsigned decode(Stream *s, const Table *table)
{
    const unsigned limit = sizeof table->symbol / sizeof *table->symbol;
    unsigned node = 1;
    while (!s->truncated) {
        if (node < limit && table->symbol[node] >= 0) return (unsigned)table->symbol[node];
        unsigned next = bit(s);
        if (node < limit) node = node * 2 + next;
    }
    return 0;
}

static size_t find(const uint8_t *data, size_t from, size_t to, const uint8_t *needle, size_t length)
{
    for (size_t at = from; at + length <= to; at++)
        if (!memcmp(data + at, needle, length)) return at;
    return 0;
}

static const char *unpack(const uint8_t *data, size_t size, size_t header, struct cle_image *out)
{
    static const uint8_t table_end[] = {
        0x01, 0x02, 0, 0, 0x03, 0x04, 0x05, 0x06, 0, 0, 0, 0, 0, 0, 0, 0, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d,
    };
    unsigned version = cle_u16(data + 28);
    if (version != 0x010f && version != 0x210c && version != 0x210f && version != 0x110d && version != 0x310d)
        return "unsupported PKLITE version or flags";
    const uint8_t *stub = data + header;
    size_t length = size - header;
    if (cle_u16(data + 20) != 0x100 || cle_u16(data + 22) != 0xfff0 || !length || stub[0] != 0xb8)
        return "unsupported PKLITE DOS entry";
    uint8_t setup[16] = {0};
    size_t have = length > 0x44 ? length - 0x44 : 0;
    if (have > sizeof setup) have = sizeof setup;
    if (have) memcpy(setup, stub + 0x44, have);
    long long para = 0;
    size_t matched = 0;
    if (!memcmp(setup, "\xfd\x8c\xdb\x53", 4)) {
        if (!memcmp(setup + 4, "\x81\xc3", 2) && !setup[7] && !memcmp(setup + 8, "\x03\xda\x8c\xcd", 4)) {
            para = setup[6];
            matched = 12;
        } else if (!memcmp(setup + 4, "\x83\xc3", 2) && !memcmp(setup + 7, "\x03\xda\x8c\xcd", 4)) {
            para = (int8_t)setup[6];
            matched = 11;
        }
    }
    if (!matched || matched > have) return "unknown PKLITE compressed stream setup";
    long long begin = (para - 16) * 16;
    bool large = version & 0x2000, extra = version & 0x1000;
    if (begin <= 0 || begin >= (long long)length) return "unsupported PKLITE codebook";
    size_t start = (size_t)begin;
    size_t table = find(stub, 0x54, start, table_end, sizeof table_end);
    if (!table || table >= start || (table + sizeof table_end + 15) / 16 * 16 != start
        || stub[table - 1] != (large ? 24 : 9))
        return "unsupported PKLITE codebook";
    static const uint8_t decoder[] = { 0xac, 0x32, 0xc2, 0xaa };
    if (extra != (find(stub, 0x54, table, decoder, sizeof decoder) != 0))
        return "PKLITE literal decoder disagrees with flags";
    Table lengths, high_bytes;
    if (large)
        codes(&lengths, "10 11 000 0010 0011 0100 01010 01011 01100 011010 011011 0111010 0111011 0111100 "
                        "01111010 01111011 01111100 011111010 011111011 011111100 011111101 011111110 011111111 "
                        "011100", 2, 24);
    else
        codes(&lengths, "010 00 100 101 1100 1101 1110 1111 011", 2, 9);
    offsets(&high_bytes);
    Stream s = { .data = stub, .size = length, .at = start, .remaining = 16 };
    s.bits = word(&s);
    out->data = cle_alloc(CLE_CONVENTIONAL + 0x200);
    size_t n = 0;
    while (!s.truncated) {
        if (!bit(&s)) {
            unsigned literal = byte(&s);
            if (s.truncated) break;
            out->data[n++] = (uint8_t)(literal ^ (extra ? s.remaining : 0));
        } else {
            unsigned run = decode(&s, &lengths);
            if (s.truncated) break;
            if (!run) {
                unsigned count = byte(&s);
                if (s.truncated) break;
                if (count == 255) break;
                if (count == 254 && large) continue;
                if (count >= 253) return "unsupported PKLITE uncompressed region";
                run = count + (large ? 25 : 10);
            }
            unsigned high = run == 2 ? 0 : decode(&s, &high_bytes);
            size_t distance = high * 256u + byte(&s);
            if (s.truncated) break;
            if (!distance || distance > n) return "invalid PKLITE match distance";
            if (run > CLE_CONVENTIONAL + 0x200 - n) return "PKLITE output exceeds conventional DOS memory";
            for (; run; run--, n++) out->data[n] = out->data[n - distance];
        }
        if (n > CLE_CONVENTIONAL) return "PKLITE output exceeds conventional DOS memory";
    }
    if (s.truncated) return "truncated PKLITE stream";
    out->size = n;
    uint32_t segment = 0;
    for (;;) {
        unsigned count = extra ? word(&s) : byte(&s);
        if (s.truncated) return "truncated PKLITE stream";
        if (count == (extra ? 65535u : 0u)) break;
        if (!extra) segment = word(&s);
        while (count--) {
            uint32_t at = segment * 16u + word(&s);
            if (s.truncated) return "truncated PKLITE stream";
            if (at + 2 > n) return "PKLITE fixup outside decoded image";
            cle_push(out, at);
        }
        if (extra) segment += 0xfff;
    }
    unsigned ss = word(&s), sp = word(&s), cs = word(&s), ip = word(&s);
    if (s.truncated) return "truncated PKLITE stream";
    if (!extra) {
        size_t at = cle_u16(data + 24) + 4u * cle_u16(data + 6);
        if (at + 26 > header) return "truncated original PKLITE DOS header";
        const uint8_t *h = data + at;
        unsigned last = cle_u16(h), pages = cle_u16(h + 2);
        long long body = ((long long)pages - 1) * 512 + (last ? last : 512) - cle_u16(h + 6) * 16ll;
        if ((long long)n != body || out->nfixup != cle_u16(h + 4) || ss != cle_u16(h + 12) || sp != cle_u16(h + 14)
            || cs != cle_u16(h + 20) || ip != cle_u16(h + 18))
            return "PKLITE original header disagrees with decoded image";
    }
    out->cs = (uint16_t)cs;
    out->ip = (uint16_t)ip;
    return NULL;
}

int cle_pklite(const uint8_t *data, size_t size, size_t header, struct cle_image *out, char error[CLE_ERROR])
{
    const char *what = size < 30 ? "unsupported PKLITE version or flags" : unpack(data, size, header, out);
    if (!what) return 0;
    cle_image_free(out);
    return cle_fail(error, what);
}
