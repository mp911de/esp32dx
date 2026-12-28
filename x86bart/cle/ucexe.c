#include <stdbool.h>
#include "internal.h"

typedef struct cle_stream Stream;

enum block { BLOCK_END, BLOCK_DATA, BLOCK_RELOCATIONS };

static unsigned append_bits(Stream *s, unsigned value, unsigned count)
{
    while (count--) {
        value = value * 2 + cle_high_bit(s, 16);
        if (s->state == CLE_REFILL) cle_load_word(s);
    }
    return value;
}

static unsigned count_ones(Stream *s, unsigned value, unsigned limit)
{
    while (value < limit && append_bits(s, 0, 1)) value++;
    return value;
}

static const uint8_t *read_widths(Stream *s, size_t count)
{
    static const uint8_t none[16];
    const uint8_t *at = s->data + s->at;
    if (s->at > s->size || count > s->size - s->at) { s->state = CLE_TRUNCATED; return none; }
    s->at += count;
    return at;
}

static enum cle_token next_token(Stream *s, const uint8_t *high, const uint8_t *length, bool full, size_t *run,
                                 size_t *distance)
{
    if (!append_bits(s, 0, 1)) return CLE_LITERAL;
    if (full) return CLE_END;
    *run = length[append_bits(s, count_ones(s, 0, 7), 1)];
    *distance = 0;
    if (*run) {
        if (*run == 15) {
            if (append_bits(s, 0, 1)) {
                unsigned more = cle_byte(s);
                *run += more == 255 ? cle_word(s) : more;
            } else *run += append_bits(s, 0, 4);
        }
        unsigned slot = append_bits(s, 0, 2);
        if (slot) slot = append_bits(s, slot, 1) - 1;
        if (slot == 6) slot = append_bits(s, slot, 1) - 6;
        if (high[slot]) *distance = append_bits(s, 1, high[slot] - 1u) * 256;
    }
    *distance += cle_byte(s);
    *run += 2;
    return CLE_MATCH;
}

static const char *expand(Stream *s, struct cle_image *out)
{
    const uint8_t *high = read_widths(s, 8), *length = read_widths(s, 16);
    size_t end = cle_word(s);
    if (end > CLE_CONVENTIONAL - out->size) return "UCEXE output exceeds conventional DOS memory";
    end += out->size;
    cle_load_word(s);
    while (!cle_truncated(s)) {
        size_t run, distance;
        switch (next_token(s, high, length, out->size == end, &run, &distance)) {
        case CLE_LITERAL:
            if (out->size == end) return "damaged UCEXE stream";
            out->data[out->size++] = (uint8_t)(cle_byte(s) + s->data[2]);
            break;
        case CLE_MATCH:
            if (!distance || distance > out->size || run > end - out->size) return "damaged UCEXE stream";
            for (; run; run--, out->size++) out->data[out->size] = out->data[out->size - distance];
            break;
        case CLE_CONTROL:
            break;
        case CLE_END:
            return NULL;
        }
    }
    return "truncated UCEXE stream";
}

static const char *relocations(Stream *s, struct cle_image *out)
{
    const uint8_t *width = read_widths(s, 16);
    unsigned count = 0;
    uint32_t segment = 0, offset = 0;
    cle_load_word(s);
    for (enum cle_walk walk = CLE_WALK_SEGMENT; walk != CLE_WALK_END && !cle_truncated(s);) {
        switch (walk) {
        case CLE_WALK_SEGMENT:
            count = cle_word(s);
            if (!count) {
                walk = CLE_WALK_END;
                break;
            }
            segment = cle_word(s) * 16u;
            offset = cle_word(s);
            cle_push(out, segment + offset);
            if (--count) walk = CLE_WALK_STEP;
            break;
        case CLE_WALK_STEP: {
            unsigned slot = append_bits(s, 0, 2);
            if (slot == 3) slot = count_ones(s, slot, 15);
            offset += append_bits(s, 1, width[slot]);
            if (offset > 0xffff) return "UCEXE fixup outside its segment";
            cle_push(out, segment + offset);
            if (!--count) walk = CLE_WALK_SEGMENT;
            break;
        }
        case CLE_WALK_END:
            break;
        }
    }
    return cle_truncated(s) ? "truncated UCEXE relocations" : NULL;
}

static const char *unpack(const uint8_t *image, size_t size, size_t stub, struct cle_image *out)
{
    if (stub > size || size - stub < 12 || stub < 6) return "unsupported UCEXE decompressor";
    out->ip = (uint16_t)cle_u16(image + stub + 8);
    out->cs = (uint16_t)cle_u16(image + stub + 10);
    out->data = cle_alloc(CLE_CONVENTIONAL);
    Stream s = { .data = image, .size = stub, .at = 6 };
    for (;;) {
        unsigned block = cle_byte(&s);
        if (cle_truncated(&s)) return "truncated UCEXE stream";
        if (block != BLOCK_END) s.at += 4;
        const char *what;
        switch (block) {
        case BLOCK_END:
            return NULL;
        case BLOCK_DATA:
            what = expand(&s, out);
            if (what) return what;
            break;
        case BLOCK_RELOCATIONS:
            return relocations(&s, out);
        default:
            return "unsupported UCEXE block";
        }
    }
}

enum cle_unpack_result cle_unpack_ucexe(const uint8_t *body, size_t size, unsigned cs, struct cle_image *out, char error[CLE_ERROR])
{
    const char *what = unpack(body, size, cs * 16u, out);
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}

enum cle_unpack_result cle_unpack_ucexe_image(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR])
{
    static const char start[] = "\x50\x1e\x0e\x1f\xfc", fixups[] = "\x33\xf6\xe8", move[] = "\x16\x07\x33\xf6\x33\xff\xb9";
    size_t entry = in->cs * 16u + in->ip;
    if (in->ip != 12 || entry >= in->size || in->size - entry < 17) return CLE_NOT_PACKED;
    const uint8_t *code = in->data + entry;
    if (memcmp(code, start, sizeof start - 1)) return CLE_NOT_PACKED;
    code += memcmp(code + 5, fixups, sizeof fixups - 1) ? 5 : 10;
    if (memcmp(code, move, sizeof move - 1)) return CLE_NOT_PACKED;
    return cle_unpack_ucexe(in->data, in->size, in->cs, out, error);
}
