#include <stdbool.h>
#include "internal.h"

#define IMAGE_LIMIT 0x100000u
#define RELOCATION_LIMIT 0x10000u
#define RELOCATION_TABLE 0x158u

typedef struct {
    const uint8_t *data;
    size_t size, at;
    unsigned word, left;
    bool short_read;
} Stream;

static unsigned byte(Stream *s)
{
    if (s->at >= s->size) { s->short_read = true; return 0; }
    return s->data[s->at++];
}

static unsigned word(Stream *s)
{
    unsigned low = byte(s);
    return low | byte(s) << 8;
}

static void load(Stream *s)
{
    s->word = word(s);
    s->left = 16;
}

static unsigned bit(Stream *s)
{
    unsigned value = s->word & 1;
    s->word >>= 1;
    if (!--s->left) load(s);
    return value;
}

static const char *relocations(const uint8_t *module, size_t size, size_t header, struct cle_image *out)
{
    Stream s = { .data = module, .size = size, .at = header + RELOCATION_TABLE };
    uint32_t segment = 0, offset = 0;
    for (;;) {
        unsigned span = byte(&s);
        if (!span) {
            span = word(&s);
            if (s.short_read) return "truncated relocation table";
            if (!span) {
                segment += 0xfff;
                if (segment > 0xffff) return "relocation segment out of range";
                continue;
            }
            if (span == 1) return NULL;
        }
        if (s.short_read) return "truncated relocation table";
        offset += span;
        segment += (offset & ~0xfu) >> 4;
        offset &= 0xf;
        if (segment > 0xffff || out->nfixup == RELOCATION_LIMIT) return "relocation table out of range";
        cle_push(out, segment * 16 + offset);
    }
}

static const char *expand(const uint8_t *module, size_t size, uint8_t *out, size_t *length)
{
    Stream s = { .data = module, .size = size };
    size_t n = 0;
    load(&s);
    for (;;) {
        if (s.short_read) return "truncated compressed stream";
        unsigned run;
        int span;
        if (bit(&s)) {
            unsigned literal = byte(&s);
            if (s.short_read) return "truncated compressed stream";
            if (n == IMAGE_LIMIT) return "image too large";
            out[n++] = (uint8_t)literal;
            continue;
        }
        if (!bit(&s)) {
            run = bit(&s) * 2;
            run += bit(&s);
            run += 2;
            span = (int)byte(&s) - 0x100;
        } else {
            unsigned low = byte(&s), high = byte(&s);
            span = (int)(low | (high & ~7u) << 5 | 0xe000) - 0x10000;
            run = (high & 7) + 2;
            if (run == 2) {
                run = byte(&s);
                if (s.short_read) return "truncated compressed stream";
                if (!run) break;
                if (run == 1) continue;
                run++;
            }
        }
        if (s.short_read) return "truncated compressed stream";
        if ((size_t)-span > n) return "match distance before the start";
        if (run > IMAGE_LIMIT - n) return "image too large";
        for (unsigned i = 0; i < run; i++, n++) out[n] = out[n - (size_t)-span];
    }
    *length = n;
    return NULL;
}

int cle_lzexe(const uint8_t *data, size_t size, struct cle_image *out, uint16_t stack[2], char error[CLE_ERROR])
{
    *out = (struct cle_image){0};
    if (size < 32 || memcmp(data, "MZ", 2) || memcmp(data + 28, "LZ91", 4))
        return cle_fail(error, "not an LZEXE 0.91 executable");
    size_t module = (size_t)cle_u16(data + 8) * 16;
    size_t header = (size_t)cle_u16(data + 22) * 16;
    if (module >= size || header + 16 > size - module) return cle_fail(error, "header outside the file");
    const uint8_t *m = data + module;
    out->ip = (uint16_t)cle_u16(m + header);
    out->cs = (uint16_t)cle_u16(m + header + 2);
    stack[1] = (uint16_t)cle_u16(m + header + 4);
    stack[0] = (uint16_t)cle_u16(m + header + 6);
    const char *what = relocations(m, size - module, header, out);
    if (!what) {
        out->data = cle_alloc(IMAGE_LIMIT);
        what = expand(m, size - module, out->data, &out->size);
    }
    if (!what) return 0;
    cle_image_free(out);
    return cle_fail(error, what);
}
