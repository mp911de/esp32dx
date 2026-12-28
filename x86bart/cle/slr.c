#include <stdbool.h>
#include "internal.h"

typedef struct {
    const uint8_t *data;
    size_t size, at;
    unsigned bits, left;
    const char *error;
} Stream;

static const uint8_t *take(Stream *s, size_t n)
{
    static const uint8_t zero[0x8000];
    if (s->error || n > s->size - s->at) {
        if (!s->error) s->error = "truncated SLR stream";
        return zero;
    }
    const uint8_t *start = s->data + s->at;
    s->at += n;
    return start;
}

static unsigned word(Stream *s) { return cle_u16(take(s, 2)); }

static unsigned bit(Stream *s)
{
    if (!s->left) {
        s->bits = word(s);
        s->left = 16;
    }
    s->left--;
    unsigned value = (s->bits >> s->left) & 1;
    if (!s->left) {
        s->bits = word(s);
        s->left = 16;
    }
    return value;
}

static unsigned field(Stream *s, unsigned n)
{
    unsigned value = 0;
    while (n--) value = value * 2 + bit(s);
    return value;
}

static unsigned high_distance(Stream *s)
{
    if (!bit(s)) {
        if (!bit(s)) return 0;
        if (!bit(s)) return 1;
        return 2 + bit(s);
    }
    if (!bit(s)) {
        if (bit(s)) return 8 + field(s, 3);
        return 4 + field(s, 2);
    }
    for (unsigned base = 16; base <= 48; base += 16)
        if (!bit(s)) return base + field(s, 4);
    return 64 + field(s, 6);
}

static bool stub_word(const uint8_t *stub, size_t size, size_t at, unsigned *out)
{
    if (size < 2 || at > size - 2) return false;
    *out = cle_u16(stub + at);
    return true;
}

static bool stream_at(Stream *s, const uint8_t *data, size_t size, long long at)
{
    *s = (Stream){ .data = data, .size = size };
    if (at < 0 || at > (long long)size) return false;
    s->at = (size_t)at;
    return true;
}

static const char *expand_outer_stage(const uint8_t *data, size_t length, size_t start, struct cle_image *out)
{
    static const struct { unsigned char base, bits; } counts[] = { {2, 1}, {4, 1}, {6, 1}, {8, 2}, {12, 3} };
    const uint8_t *stub = data + start;
    size_t stub_size = length - start;
    unsigned first, second, cs, ip;
    if (!stub_word(stub, stub_size, 0x6a, &first) || !stub_word(stub, stub_size, 0x208, &second))
        return "truncated SLR word";
    size_t prefix = 16u * first;
    if ((long long)prefix != (long long)start - 16ll * second) return "invalid SLR prefix";
    Stream s;
    if (!stream_at(&s, data, start, (long long)prefix)) return "invalid SLR stream bounds";
    size_t n = prefix;
    out->data = cle_alloc((prefix > CLE_CONVENTIONAL ? prefix : CLE_CONVENTIONAL) + 0x200);
    memcpy(out->data, data, prefix);
    while (n < CLE_CONVENTIONAL) {
        unsigned selector = bit(&s);
        if (s.error) return s.error;
        if (selector) {
            out->data[n] = *take(&s, 1);
            if (s.error) return s.error;
            n++;
            continue;
        }
        unsigned count = 0, direct = 0;
        size_t i = 0;
        for (; i < sizeof counts / sizeof *counts; i++) {
            if (bit(&s)) continue;
            count = counts[i].base + field(&s, counts[i].bits);
            direct = counts[i].base == 2 && count == 2;
            break;
        }
        if (i == sizeof counts / sizeof *counts) {
            count = *take(&s, 1);
            if (s.error) return s.error;
            if (count > 0x81) {
                if (!stub_word(stub, stub_size, 13, &cs) || !stub_word(stub, stub_size, 11, &ip))
                    return "truncated SLR word";
                out->size = n;
                out->cs = (uint16_t)cs;
                out->ip = (uint16_t)ip;
                return NULL;
            }
            if (count == 0x81) continue;
        }
        unsigned high = direct ? 0 : high_distance(&s);
        size_t distance = high * 256u + *take(&s, 1) + 1;
        if (s.error) return s.error;
        if (distance > n) return "invalid SLR backreference";
        while (count--) {
            out->data[n] = out->data[n - distance];
            n++;
        }
    }
    return "SLR output exceeds conventional RAM";
}

static const char *unpack_second_layer(const uint8_t *data, size_t length, size_t start, struct cle_image *out)
{
    const uint8_t *stub = data + start;
    size_t stub_size = length - start;
    unsigned back, command, cs, ip;
    if (!stub_word(stub, stub_size, 0x144, &back)) return "truncated SLR word";
    Stream s;
    if (!stream_at(&s, data, start, (long long)start - 16ll * back)) return "invalid SLR stream bounds";
    if (!stub_word(stub, stub_size, 0x146, &command)) return "truncated SLR word";
    size_t n = 0;
    out->data = cle_alloc(CLE_CONVENTIONAL + 0x10000);
    uint8_t *relocated = cle_alloc(CLE_CONVENTIONAL + 0x10000);
    const char *what = "SLR output exceeds conventional RAM";
    while (n <= CLE_CONVENTIONAL) {
        if (command < 0x8000) {
            const uint8_t *literal = take(&s, command + 1u);
            if (s.error) break;
            memcpy(out->data + n, literal, command + 1u);
            n += command + 1u;
        } else if (command != 0xffff) {
            size_t width = command < 0xa000 ? 1 : command < 0xe000 ? 2 : 4;
            size_t repeat = command - (command < 0xa000 ? 0x7fffu : command < 0xe000 ? 0x9fffu : 0xdfffu);
            const uint8_t *unit = take(&s, width);
            if (s.error) break;
            for (size_t i = 0; i < repeat; i++, n += width) memcpy(out->data + n, unit, width);
        } else {
            unsigned count = word(&s);
            if (s.error) break;
            if (!count) {
                if (!stub_word(stub, stub_size, 0x142, &cs) || !stub_word(stub, stub_size, 0x140, &ip)) {
                    what = "truncated SLR word";
                    break;
                }
                out->size = n;
                out->cs = (uint16_t)cs;
                out->ip = (uint16_t)ip;
                for (size_t pos = 0; pos < n; pos++)
                    if (relocated[pos]) cle_push(out, (uint32_t)pos);
                what = NULL;
                break;
            }
            size_t base = word(&s) * 16u;
            const char *bad = NULL;
            while (!bad && !s.error && count--) {
                unsigned offset = word(&s), value = word(&s);
                if (s.error) break;
                do {
                    size_t pos = base + offset;
                    if (pos < n && relocated[pos]) { bad = "duplicate SLR relocation"; break; }
                    if (n < 2 || pos > n - 2) { bad = "truncated SLR word"; break; }
                    offset = cle_u16(out->data + pos);
                    relocated[pos] = 1;
                    out->data[pos] = (uint8_t)value;
                    out->data[pos + 1] = (uint8_t)(value >> 8);
                } while (offset != 0xffff);
            }
            if (bad) { what = bad; break; }
            if (s.error) break;
        }
        command = word(&s);
        if (s.error) break;
    }
    free(relocated);
    return s.error ? s.error : what;
}

enum cle_unpack_result cle_unpack_slr(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR])
{
    static const char notice[] = "Copyright (C) SLR Systems 1990-91";
    size_t start = in->cs * 16u;
    if (in->ip || start > in->size || in->size - start < 0x208) return CLE_NOT_PACKED;
    if (memcmp(in->data + start, "\x87\xc0\xeb\x0b", 4) || memcmp(in->data + start + 0x1e7, notice, sizeof notice - 1))
        return CLE_NOT_PACKED;
    struct cle_image packed = {0};
    const char *what = expand_outer_stage(in->data, in->size, start, &packed);
    if (!what) {
        size_t next = packed.cs * 16u;
        if (packed.ip != 2 || next > packed.size || packed.size - next < 0x81
            || memcmp(packed.data + next + 2, "\x87\xc0\xfc\x8c\xda\x83\xc2\x10", 8)
            || memcmp(packed.data + next + 0x7c, "\x2e\xff\x2e\x40\x01", 5))
            what = "unsupported SLR relocation loader";
        else
            what = unpack_second_layer(packed.data, packed.size, next, out);
    }
    cle_image_free(&packed);
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}
