#include "internal.h"

#define DECODER "\xad\x8b\xe8\xb2\x10"
#define EXE_100 "\xfc\x06\x1e\x0e\x8c\xc8\x01\x06\x38\x01\xba"
#define COM_100 "\xfd\xf3\xa5\xfc\x8b\xf7\xbf\x00\x01\xad"
#define COM_EXIT "\xea\x00\x01\xf0\xff\x5d\xea"
#define MATCHES(at, bytes) (!memcmp(at, bytes, sizeof bytes - 1))

enum { STUB = 0x60, HEADER = 28, ROOM = CLE_CONVENTIONAL + HEADER };

typedef struct cle_stream Stream;

size_t cle_diet_stream_at(const uint8_t *data, size_t size)
{
    if (size < STUB) return 0;
    for (size_t at = 0; at + 20 <= STUB; at++) {
        if (!MATCHES(data + at, DECODER)) continue;
        unsigned jump = data[at + 5];
        size_t mark = at + (jump == 0xea ? 10 : jump == 0xe9 ? 8 : 6);
        if ((jump == 0xea || jump == 0xe9 || jump == 0xcb) && MATCHES(data + mark, "dlz")) return mark + 11;
    }
    if (MATCHES(data + 3, EXE_100) && MATCHES(data + 0x30, DECODER "\xea")) return 0x3a;
    if (MATCHES(data + 0x11, COM_100) && MATCHES(data + 0x1b, DECODER "\xe9")) return 0x25;
    return 0;
}

static unsigned length(Stream *s)
{
    for (unsigned run = 3; run < 7; run++)
        if (cle_bit(s)) return run;
    if (cle_bit(s)) return 7 + cle_bit(s);
    if (cle_bit(s)) return 17 + cle_byte(s);
    unsigned run = cle_bit(s) << 2;
    run |= cle_bit(s) << 1;
    return 9 + (run | cle_bit(s));
}

static enum cle_token next_token(Stream *s, unsigned *run, size_t *distance)
{
    if (cle_bit(s)) return CLE_LITERAL;
    unsigned far = cle_bit(s), low = cle_byte(s), high = 0xff;
    *run = 2;
    if (far) {
        high = high << 1 | cle_bit(s);
        if (!cle_bit(s)) {
            unsigned bias = 2;
            for (int i = 0; i < 3 && !cle_bit(s); i++, bias <<= 1) high = high << 1 | cle_bit(s);
            high -= bias;
        }
        *run = length(s);
    } else if (cle_bit(s)) {
        for (int i = 0; i < 3; i++) high = high << 1 | cle_bit(s);
        high--;
    } else if (low == 0xff) {
        return cle_bit(s) ? CLE_CONTROL : CLE_END;
    }
    *distance = 0x10000 - ((high & 0xff) << 8 | low);
    return CLE_MATCH;
}

static const char *expand(Stream *s, struct cle_image *out)
{
    cle_load_word(s);
    while (!cle_truncated(s)) {
        unsigned run;
        size_t distance;
        switch (next_token(s, &run, &distance)) {
        case CLE_LITERAL:
            if (out->size == CLE_CONVENTIONAL) return "DIET output exceeds conventional DOS memory";
            out->data[out->size++] = (uint8_t)cle_byte(s);
            break;
        case CLE_MATCH:
            if (cle_truncated(s)) break;
            if (distance > out->size) return "invalid DIET match distance";
            if (run > CLE_CONVENTIONAL - out->size) return "DIET output exceeds conventional DOS memory";
            for (; run; run--, out->size++) out->data[out->size] = out->data[out->size - distance];
            break;
        case CLE_CONTROL:
            break;
        case CLE_END:
            return cle_truncated(s) ? "truncated DIET stream" : NULL;
        }
    }
    return "truncated DIET stream";
}

static enum cle_walk next_relocation(Stream *s, unsigned left, unsigned *value)
{
    if (!left) return CLE_WALK_END;
    *value = cle_word(s);
    return *value & 0x8000 ? CLE_WALK_STEP : CLE_WALK_SEGMENT;
}

static const char *restore_mz(struct cle_image *out)
{
    for (size_t at = out->size; at--;) {
        const uint8_t *header = out->data + at;
        unsigned last = cle_u16(header + 2) & 511;
        if (memcmp(header, "MZ", 2)
            || (cle_u16(header + 4) - 1ll) * 512 + (last ? last : 512) - cle_u16(header + 8) * 16ll != (long long)at)
            continue;
        Stream s = { .data = out->data, .size = ROOM, .at = at + cle_u16(header + 24) };
        unsigned segment = 0, offset = 0, value, left = cle_u16(header + 6);
        for (enum cle_walk walk; (walk = next_relocation(&s, left, &value)) != CLE_WALK_END; left--) {
            if (walk == CLE_WALK_STEP) {
                offset += value << 1 & 0x8000 ? value : value & 0x7fff;
            } else {
                segment = value;
                offset = cle_word(&s);
            }
            offset &= 0xffff;
            if (cle_truncated(&s) || segment * 16u + offset + 2 > at) return "invalid DIET relocation table";
            cle_push(out, segment * 16u + offset);
        }
        if (s.at < out->size) return "invalid DIET relocation table";
        out->cs = (uint16_t)cle_u16(header + 22);
        out->ip = (uint16_t)cle_u16(header + 20);
        out->size = at;
        return NULL;
    }
    return "DIET original DOS header not found";
}

enum cle_unpack_result cle_unpack_diet(const uint8_t *data, size_t size, bool *mz, struct cle_image *out, char error[CLE_ERROR])
{
    size_t start = cle_diet_stream_at(data, size);
    if (!start) return CLE_NOT_PACKED;
    Stream s = { .data = data, .size = size, .at = start };
    out->data = cle_alloc(ROOM);
    const char *what = expand(&s, out);
    bool com = !*mz;
    for (size_t at = s.at; !what && !com && at + sizeof COM_EXIT - 1 <= size; at++) com = MATCHES(data + at, COM_EXIT);
    uint16_t roots[2];
    if (!what && com && !cle_read_driver_entries(out->data, out->size, roots, error)) {
        cle_image_free(out);
        return CLE_NOT_PACKED;
    }
    if (!what && com && (!out->size || out->size > 0xff00)) what = "DIET output is not a 1..65280 byte flat COM file";
    if (!what && !com) what = restore_mz(out);
    if (what) {
        cle_image_free(out);
        cle_fail(error, what);
        return CLE_UNPACK_REJECTED;
    }
    if (com) out->ip = 0x100;
    *mz = !com;
    return CLE_UNPACKED;
}
