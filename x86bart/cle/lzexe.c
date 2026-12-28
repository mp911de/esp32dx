#include <stdbool.h>
#include "internal.h"

#define IMAGE_LIMIT 0x100000u
#define RELOCATION_LIMIT 0x10000u
#define RELOCATION_TABLE 0x158u

typedef struct cle_stream Stream;

static enum cle_walk next_relocation(Stream *s, unsigned *span)
{
    *span = cle_byte(s);
    if (*span) return CLE_WALK_STEP;
    *span = cle_word(s);
    return !*span ? CLE_WALK_SEGMENT : *span == 1 ? CLE_WALK_END : CLE_WALK_STEP;
}

static const char *relocations(const uint8_t *module, size_t size, size_t header, struct cle_image *out)
{
    Stream s = { .data = module, .size = size, .at = header + RELOCATION_TABLE };
    uint32_t segment = 0, offset = 0;
    for (;;) {
        unsigned span;
        enum cle_walk walk = next_relocation(&s, &span);
        if (cle_truncated(&s)) return "truncated relocation table";
        switch (walk) {
        case CLE_WALK_SEGMENT:
            segment += 0xfff;
            if (segment > 0xffff) return "relocation segment out of range";
            break;
        case CLE_WALK_STEP:
            offset += span;
            segment += (offset & ~0xfu) >> 4;
            offset &= 0xf;
            if (segment > 0xffff || out->nfixup == RELOCATION_LIMIT) return "relocation table out of range";
            cle_push(out, segment * 16 + offset);
            break;
        case CLE_WALK_END:
            return NULL;
        }
    }
}

static enum cle_token next_token(Stream *s, unsigned *run, size_t *distance)
{
    if (cle_bit(s)) return CLE_LITERAL;
    if (!cle_bit(s)) {
        *run = cle_bit(s) * 2;
        *run += cle_bit(s) + 2;
        *distance = 0x100 - cle_byte(s);
        return CLE_MATCH;
    }
    unsigned low = cle_byte(s), high = cle_byte(s);
    *distance = 0x10000 - (low | (high & ~7u) << 5 | 0xe000);
    *run = (high & 7) + 2;
    if (*run > 2) return CLE_MATCH;
    *run = cle_byte(s) + 1;
    return *run == 1 ? CLE_END : *run == 2 ? CLE_CONTROL : CLE_MATCH;
}

static const char *expand(const uint8_t *module, size_t size, uint8_t *out, size_t *length)
{
    Stream s = { .data = module, .size = size };
    size_t n = 0;
    cle_load_word(&s);
    for (;;) {
        unsigned run = 0;
        size_t distance = 0;
        enum cle_token token = next_token(&s, &run, &distance);
        unsigned literal = token == CLE_LITERAL ? cle_byte(&s) : 0;
        if (cle_truncated(&s)) return "truncated compressed stream";
        switch (token) {
        case CLE_LITERAL:
            if (n == IMAGE_LIMIT) return "image too large";
            out[n++] = (uint8_t)literal;
            break;
        case CLE_MATCH:
            if (distance > n) return "match distance before the start";
            if (run > IMAGE_LIMIT - n) return "image too large";
            for (; run; run--, n++) out[n] = out[n - distance];
            break;
        case CLE_CONTROL:
            break;
        case CLE_END:
            *length = n;
            return NULL;
        }
    }
}

static const char *unpack(const uint8_t *module, size_t size, size_t header, struct cle_image *out, uint16_t stack[2])
{
    if (header >= size || size - header < 16) return "header outside the file";
    out->ip = (uint16_t)cle_u16(module + header);
    out->cs = (uint16_t)cle_u16(module + header + 2);
    stack[1] = (uint16_t)cle_u16(module + header + 4);
    stack[0] = (uint16_t)cle_u16(module + header + 6);
    const char *what = relocations(module, size, header, out);
    if (what) return what;
    out->data = cle_alloc(IMAGE_LIMIT);
    return expand(module, size, out->data, &out->size);
}

int cle_lzexe(const uint8_t *data, size_t size, struct cle_image *out, uint16_t stack[2], char error[CLE_ERROR])
{
    *out = (struct cle_image){0};
    if (size < 32 || memcmp(data, "MZ", 2) || memcmp(data + 28, "LZ91", 4))
        return cle_fail(error, "not an LZEXE 0.91 executable");
    size_t module = (size_t)cle_u16(data + 8) * 16;
    const char *what = module >= size
        ? "header outside the file"
        : unpack(data + module, size - module, (size_t)cle_u16(data + 22) * 16, out, stack);
    if (!what) return 0;
    cle_image_free(out);
    return cle_fail(error, what);
}

enum cle_unpack_result cle_unpack_lzexe_image(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR])
{
    static const char code[] = "\x06\x0e\x1f\x8b\x0e\x0c\x00\x8b\xf1\x4e\x89\xf7\x8c\xdb\x03\x1e\x0a\x00";
    size_t header = in->cs * 16u, entry = header + 14;
    if (in->ip != 14 || entry >= in->size || in->size - entry < sizeof code - 1
        || memcmp(in->data + entry, code, sizeof code - 1))
        return CLE_NOT_PACKED;
    uint16_t stack[2];
    const char *what = unpack(in->data, in->size, header, out, stack);
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}
