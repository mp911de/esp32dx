#include <stdbool.h>
#include "internal.h"

enum { HEADER = 18, CODE = 12, TABLE = 0x29a, SYMBOLS = 31, LONGEST = 16 };
static const uint32_t code_crc = 0xba74009d;

typedef struct {
    const uint8_t *data;
    size_t size, at;
    uint32_t bits;
    unsigned left;
    bool failed;
} Stream;

typedef struct {
    uint8_t symbol[SYMBOLS];
    unsigned count[LONGEST + 1];
} Codes;

static unsigned high_first(const uint8_t *at, unsigned bytes)
{
    unsigned value = 0;
    while (bytes--) value = value << 8 | *at++;
    return value;
}

static unsigned field(Stream *s, unsigned n)
{
    if (s->left < n) {
        if (s->size - s->at < 2) {
            s->failed = true;
            return 0;
        }
        s->bits |= (uint32_t)cle_u16(s->data + s->at) << s->left;
        s->at += 2;
        s->left += 16;
    }
    unsigned value = s->bits & ((1u << n) - 1);
    s->bits >>= n;
    s->left -= n;
    return value;
}

static void read_codes(Stream *s, Codes *codes)
{
    uint8_t length[SYMBOLS] = {0};
    unsigned symbols = field(s, 5), n = 0;
    *codes = (Codes){0};
    for (unsigned i = 0; i < symbols; i++) length[i] = (uint8_t)field(s, 4);
    for (unsigned bits = 1; bits <= LONGEST; bits++)
        for (unsigned i = 0; i < symbols; i++)
            if (length[i] == bits) {
                codes->symbol[n++] = (uint8_t)i;
                codes->count[bits]++;
            }
}

static unsigned number(Stream *s, const Codes *codes)
{
    unsigned code = 0, first = 0, index = 0;
    for (unsigned bits = 1; bits <= LONGEST && !s->failed; bits++) {
        code = code << 1 | field(s, 1);
        first <<= 1;
        if (code >= first && code - first < codes->count[bits]) {
            unsigned symbol = codes->symbol[index + code - first];
            if (symbol < 2) return symbol;
            if (symbol > 16) break;
            return 1u << (symbol - 1) | field(s, symbol - 1);
        }
        first += codes->count[bits];
        index += codes->count[bits];
    }
    s->failed = true;
    return 0;
}

static unsigned check(const uint8_t *data, size_t size)
{
    unsigned crc = 0;
    while (size--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0xa001 : 0);
    }
    return crc;
}

static bool expand(Stream *s, unsigned chunks, uint8_t *out, size_t size)
{
    size_t n = 0;
    field(s, 2);
    unsigned key = field(s, 16);
    while (chunks--) {
        Codes literals, distances, lengths;
        read_codes(s, &literals);
        read_codes(s, &distances);
        read_codes(s, &lengths);
        for (unsigned left = field(s, 16);; ) {
            size_t run = number(s, &literals);
            if (s->failed || run > s->size - s->at || run > size - n) return false;
            for (size_t i = 0; i < run; i++) out[n++] = s->data[s->at++] ^ (uint8_t)key;
            if (run) key = (key >> 1 | key << 15) & 0xffff;
            if (!--left) break;
            size_t distance = number(s, &distances) + 1, length = number(s, &lengths) + 2;
            if (s->failed || distance > n || length > size - n) return false;
            for (; length--; n++) out[n] = out[n - distance];
        }
    }
    return n == size;
}

static const char *relocations(const uint8_t *table, size_t size, struct cle_image *out)
{
    size_t at = 0;
    while (at < size && table[at]) {
        unsigned count = table[at++];
        if (size - at < 2 + count) break;
        uint32_t segment = cle_u16(table + at) * 16u;
        uint16_t offset = 0;
        at += 2;
        while (count--) {
            offset = (uint16_t)(offset + table[at++]);
            if (segment + offset + 2 > out->size) return "ProPack relocation outside the image";
            cle_push(out, segment + offset);
        }
    }
    return at < size && !table[at] ? NULL : "truncated ProPack relocations";
}

static enum cle_unpack_result reject(struct cle_image *out, char error[CLE_ERROR], const char *what)
{
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}

enum cle_unpack_result cle_unpack_propack(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR])
{
    size_t start = in->cs * 16u;
    if (in->size < HEADER || memcmp(in->data, "RNC\x01", 4)) return CLE_NOT_PACKED;
    const uint8_t *stub = in->data + start;
    if (in->ip != CODE || start < HEADER || start > in->size || in->size - start <= TABLE
        || cle_crc32(0, stub + CODE, TABLE - CODE) != code_crc)
        return reject(out, error, "unsupported ProPack decompressor");
    size_t size = high_first(in->data + 4, 4), packed = high_first(in->data + 8, 4);
    if (!size || size > CLE_CONVENTIONAL || packed > start - HEADER)
        return reject(out, error, "invalid ProPack image bounds");
    Stream s = { .data = in->data + HEADER, .size = start - HEADER };
    out->data = cle_alloc(size);
    out->size = size;
    const char *what = NULL;
    if (!expand(&s, in->data[17], out->data, size) || check(out->data, size) != high_first(in->data + 12, 2))
        what = "invalid ProPack stream";
    if (!what) what = relocations(stub + TABLE, in->size - start - TABLE, out);
    if (what) return reject(out, error, what);
    out->ip = (uint16_t)cle_u16(stub);
    out->cs = (uint16_t)cle_u16(stub + 2);
    return CLE_UNPACKED;
}
