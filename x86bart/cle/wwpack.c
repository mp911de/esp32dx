#include <stdbool.h>
#include "internal.h"

#define OUTPUT_LIMIT (CLE_CONVENTIONAL + 0x10000u)

typedef struct cle_stream Stream;

typedef struct {
    unsigned size, start;
    bool leading_flag, far_matches;
} Stub;

static unsigned read_bits(Stream *s, unsigned count)
{
    unsigned value = 0;
    while (count--) {
        value = value << 1 | cle_high_bit(s, 16);
        if (s->state == CLE_REFILL) cle_load_word(s);
    }
    return value;
}

static const Stub *find_stub(const uint8_t *code, size_t size)
{
    static const Stub stubs[] = {
        {68, 13, true, false}, {69, 7, true, false}, {64, 3, false, false}, {63, 3, false, false}, {65, 3, false, true},
    };
    if (size < 14 || code[0] != 0xb8 || memcmp(code + 3, "\x8c\xca\x03\xd0\x8c\xc9\x81\xc1", 8) || code[13] != 0x51)
        return NULL;
    for (size_t i = 0; i < sizeof stubs / sizeof *stubs; i++) {
        const Stub *stub = &stubs[i];
        if (stub->size <= size && code[stub->size - 1] == 0xcb && code[stub->size - stub->start - 1] == 0xbe)
            return stub;
    }
    return NULL;
}

static unsigned match_length(Stream *s)
{
    if (!read_bits(s, 1)) return 4 + read_bits(s, 1);
    unsigned value = read_bits(s, 3);
    if (value) return value + 5;
    value = read_bits(s, 4);
    if (value) return value + 12;
    for (unsigned width = 5; width < 8; width++)
        if (read_bits(s, 1)) return read_bits(s, width) + (1u << width) - 4;
    return read_bits(s, 14);
}

static size_t match_distance(Stream *s, bool far_matches)
{
    unsigned code = read_bits(s, 3), width = code < 3 ? code + 5 : code < 5 ? 2 * code + 2 + read_bits(s, 1) : code + 7;
    size_t base = (1u << width) - 31;
    if (far_matches && code > 5) {
        width = code + 8;
        base = code == 6 ? 0x1fe1 : 0x5fe1;
    } else if (code == 7) {
        width = 15;
        base = 0x3fe1;
    }
    return base + read_bits(s, width);
}

static enum cle_token next_token(Stream *s)
{
    return read_bits(s, 1) ? CLE_MATCH : CLE_LITERAL;
}

static size_t find_byte(const uint8_t *data, size_t n, unsigned rank)
{
    bool seen[256] = {false};
    size_t distance = 0;
    while (rank && distance < n) {
        uint8_t value = data[n - ++distance];
        rank -= !seen[value];
        seen[value] = true;
    }
    return rank ? 0 : distance;
}

static enum cle_token read_match(Stream *s, bool far_matches, const uint8_t *data, size_t n, unsigned *run,
                                 size_t *distance)
{
    unsigned kind = read_bits(s, 2);
    if (kind == 2) {
        *run = 1;
        *distance = find_byte(data, n, read_bits(s, 4) + 1);
        return CLE_MATCH;
    }
    if (kind == 3) {
        unsigned code = read_bits(s, 2), width = code + 5 + (code > 1), value = read_bits(s, width);
        if (code == 3 && value == 0x1ff) return read_bits(s, 1) ? CLE_CONTROL : CLE_END;
        *distance = value + (1u << width) - (code > 1 ? 159 : 31);
        *run = 2;
        return CLE_MATCH;
    }
    *distance = match_distance(s, far_matches);
    *run = kind ? 3 : match_length(s);
    return CLE_MATCH;
}

static const char *expand(Stream *s, const Stub *stub, struct cle_image *out)
{
    size_t n = 0;
    out->data = cle_alloc(OUTPUT_LIMIT);
    cle_load_word(s);
    if (stub->leading_flag && read_bits(s, 1)) return "invalid WWPack stream";
    for (enum cle_token token = CLE_LITERAL;; token = next_token(s)) {
        if (cle_truncated(s)) return "truncated WWPack stream";
        if (n == OUTPUT_LIMIT) return "WWPack output exceeds conventional DOS memory";
        unsigned run = 0;
        size_t distance = 0;
        if (token == CLE_MATCH) token = read_match(s, stub->far_matches, out->data, n, &run, &distance);
        switch (token) {
        case CLE_LITERAL:
            out->data[n++] = (uint8_t)cle_byte(s);
            break;
        case CLE_MATCH:
            if (!distance) return "invalid WWPack byte reference";
            if (cle_truncated(s)) return "truncated WWPack stream";
            if (distance > n) return "invalid WWPack match distance";
            if (run > OUTPUT_LIMIT - n) return "WWPack output exceeds conventional DOS memory";
            for (; run; run--, n++) out->data[n] = out->data[n - distance];
            break;
        case CLE_CONTROL:
            break;
        case CLE_END:
            out->size = n;
            return cle_truncated(s) ? "truncated WWPack stream" : NULL;
        }
    }
}

static const char unsupported[] = "unsupported WWPack version or flags";

static enum cle_walk next_relocation(Stream *s, unsigned left, unsigned *step)
{
    if (!left) return CLE_WALK_END;
    *step = cle_byte(s);
    if (*step == 1) return CLE_WALK_SEGMENT;
    if (!*step) *step = cle_word(s);
    return CLE_WALK_STEP;
}

static const char *relocate(struct cle_image *out, unsigned segment, unsigned offset)
{
    size_t code = segment * 16u + offset;
    if (code + 21 > out->size) return unsupported;
    const uint8_t *stub = out->data + code;
    bool old = stub[3] == 0xba;
    const uint8_t *start = stub + (old ? 6 : 3), *base = stub + (old ? 16 : 11);
    Stream s = { .data = out->data, .size = out->size, .at = segment * 16u + cle_u16(stub + 1) };
    if (code < (old ? 2 : 1) || stub[0] != 0xbe || start[0] != 0xbf || start[3] != 0xb9 || memcmp(base, "\x81\xed", 2)
        || s.at < code + 21 || s.at > s.size || s.data[s.at - 1] != 0xcb)
        return unsupported;
    out->cs = (uint16_t)(segment - cle_u16(base + 2));
    out->ip = (uint16_t)cle_u16(s.data + s.at - (old ? 3 : 6));
    if (out->cs != cle_u16(stub + (old ? 4 : 19))) return unsupported;
    out->size = code - (old ? 2 : 1);
    unsigned left = cle_u16(start + 4), step = cle_u16(start + 1);
    uint32_t at = 0;
    for (enum cle_walk walk = left ? CLE_WALK_STEP : CLE_WALK_END; walk != CLE_WALK_END;
         walk = next_relocation(&s, left, &step)) {
        if (walk == CLE_WALK_SEGMENT) {
            at += 0x10000;
            continue;
        }
        if (cle_truncated(&s)) return "truncated WWPack relocation table";
        at += step;
        if (at + 2 > out->size) return "WWPack fixup outside decoded image";
        cle_push(out, at);
        left--;
    }
    return NULL;
}

static const char *unpack(const uint8_t *body, size_t size, unsigned cs, unsigned ip, struct cle_image *out)
{
    size_t entry = cs * 16u + ip;
    const Stub *stub = entry < size ? find_stub(body + entry, size - entry) : NULL;
    if (!stub) {
        out->size = size;
        out->data = cle_alloc(size);
        memcpy(out->data, body, size);
        return relocate(out, cs, ip);
    }
    unsigned segment = cle_u16(body + entry + 11);
    const uint8_t *offset = body + entry + 14;
    offset += offset[0] == 0x33 ? 3 : 1;
    Stream s = { .data = body, .size = size, .at = entry + stub->size };
    const char *what = expand(&s, stub, out);
    return what ? what : relocate(out, segment, *offset);
}

enum cle_unpack_result cle_unpack_wwpack(const uint8_t *body, size_t size, unsigned cs, unsigned ip, struct cle_image *out,
               char error[CLE_ERROR])
{
    size_t entry = cs * 16u + ip;
    bool known = entry < size && find_stub(body + entry, size - entry);
    const char *what = unpack(body, size, cs, ip, out);
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return known || what != unsupported ? CLE_UNPACK_REJECTED : CLE_NOT_PACKED;
}
