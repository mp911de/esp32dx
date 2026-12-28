#include <stdbool.h>
#include "internal.h"

enum { NRV2B = 3, NRV2D = 6, NRV2E = 9, LZMA = 14, DOS_EXE = 3, PACK_HEADER = 27 };
enum { NO_FIXUPS = 1, FAR_JUMP = 2, HEADER_WORDS = 0x3c };
enum token { LITERAL, MATCH, REPEAT, END };

typedef struct {
    struct cle_stream in;
    bool wide;
} Stream;

static unsigned bit(Stream *s)
{
    const unsigned width = s->wide ? 16 : 8;
    if (s->in.state == CLE_REFILL) cle_load(&s->in, s->wide ? cle_word(&s->in) : cle_byte(&s->in), width);
    return cle_high_bit(&s->in, width);
}

static unsigned u24(const uint8_t *at)
{
    return cle_u16(at) | (unsigned)at[2] << 16;
}

static uint32_t adler32(const uint8_t *data, size_t size)
{
    uint32_t low = 1, high = 0;
    for (size_t i = 0; i < size; i++) {
        low = (low + data[i]) % 65521;
        high = (high + low) % 65521;
    }
    return high << 16 | low;
}

static unsigned long_run(Stream *s)
{
    unsigned run = 1;
    do run = (run * 2 + bit(s)) & 0xffff;
    while (!bit(s) && !cle_truncated(&s->in));
    return run + 2;
}

static unsigned match_offset(Stream *s, unsigned method)
{
    unsigned offset = 1;
    while (!cle_truncated(&s->in)) {
        offset = (offset * 2 + bit(s)) & 0xffff;
        if (method == NRV2B && !offset) return 0;
        if (bit(s)) return offset;
        if (method == NRV2B) continue;
        offset = ((offset - 1) * 2 + bit(s)) & 0xffff;
        if (offset & 0x8000) return 0;
    }
    return 0;
}

static enum token next_token(Stream *s, unsigned method, unsigned *offset)
{
    if (bit(s)) return LITERAL;
    *offset = match_offset(s, method);
    return !*offset ? END : *offset == 2 ? REPEAT : MATCH;
}

static const char *expand(Stream *s, unsigned method, uint8_t *out, size_t size, size_t *length)
{
    size_t n = 0, distance = 1;
    for (;;) {
        unsigned offset = 0, low = 0;
        enum token token = next_token(s, method, &offset);
        unsigned literal = token == LITERAL ? cle_byte(&s->in) : 0;
        if (cle_truncated(&s->in)) return "truncated UPX stream";
        switch (token) {
        case LITERAL:
            if (n == size) return "UPX output exceeds its declared size";
            out[n++] = (uint8_t)literal;
            continue;
        case MATCH:
            distance = (offset - 3) * (size_t)256 + cle_byte(&s->in);
            low = method == NRV2B ? bit(s) : ~distance & 1;
            distance = (method == NRV2B ? distance : distance >> 1) + 1;
            break;
        case REPEAT:
            low = bit(s);
            break;
        case END:
            *length = n;
            return NULL;
        }
        size_t run;
        if (method == NRV2E) {
            run = low ? bit(s) : bit(s) ? 2 + bit(s) : long_run(s);
            run += 2;
        } else {
            run = low * 2 + bit(s);
            if (!run) run = long_run(s);
            run++;
        }
        run += distance > (method == NRV2B ? 0xd00 : 0x500);
        if (cle_truncated(&s->in)) return "truncated UPX stream";
        if (distance > n) return "invalid UPX match distance";
        if (run > size - n) return "UPX output exceeds its declared size";
        for (; run; run--, n++) out[n] = out[n - distance];
    }
}

static const char *relocate(struct cle_image *out)
{
    size_t length = out->size < 2 ? 0 : cle_u16(out->data + out->size - 2);
    if (length < 4 || length > out->size) return "invalid UPX relocation table";
    out->size -= length;
    struct cle_stream s = { .data = out->data, .size = out->size + length, .at = out->size };
    unsigned skips = cle_word(&s), last_segment = cle_word(&s);
    size_t segment = 0, at = 0;
    unsigned offset = 0;
    for (enum cle_walk walk = CLE_WALK_SEGMENT; walk != CLE_WALK_END;) {
        unsigned step;
        switch (walk) {
        case CLE_WALK_SEGMENT:
            offset = cle_word(&s);
            segment += cle_word(&s) * (size_t)16;
            break;
        case CLE_WALK_STEP:
            step = cle_byte(&s);
            if (step == 1) {
                offset += 0xfe;
                if (offset > 0xffff) walk = CLE_WALK_SEGMENT;
                else if (!--skips) walk = CLE_WALK_END;
                continue;
            }
            if (!step) {
                for (at += 2;; at++) {
                    if (at + 5 > out->size) return "UPX far call outside decoded image";
                    if (out->data[at] == 0x9a && cle_u16(out->data + at + 3) <= last_segment) break;
                }
                offset = (unsigned)(at - segment);
                step = 3;
            }
            offset = (offset + step) & 0xffff;
            break;
        case CLE_WALK_END:
            break;
        }
        at = segment + offset;
        if (cle_truncated(&s)) return "truncated UPX relocation table";
        if (at + 2 > out->size) return "UPX fixup outside decoded image";
        cle_push(out, (uint32_t)at);
        walk = CLE_WALK_STEP;
    }
    return NULL;
}

static const char *read_entry(const uint8_t *code, size_t size, bool far_jump, struct cle_image *out)
{
    static const char unsupported[] = "unsupported UPX program start";
    if (size < 10) return unsupported;
    const uint8_t *end = code + size;
    if (far_jump) {
        if (end[-5] != 0xea) return unsupported;
        out->ip = (uint16_t)cle_u16(end - 4);
        out->cs = (uint16_t)cle_u16(end - 2);
        return NULL;
    }
    if (memcmp(end - 6, "\x55\xb8", 2) || memcmp(end - 2, "\x50\xcb", 2)) return unsupported;
    out->ip = (uint16_t)cle_u16(end - 4);
    out->cs = memcmp(end - 10, "\x81\xc5", 2) ? 0 : (uint16_t)cle_u16(end - 8);
    return NULL;
}

static const char *unpack(const uint8_t *header, size_t size, const uint8_t *code, size_t code_size,
                          struct cle_image *out)
{
    unsigned method = header[6];
    const uint8_t *data = header + PACK_HEADER;
    size_t unpacked = u24(header + 16), packed = u24(header + 19), length = unpacked;
    if (header[5] != DOS_EXE || header[25]
        || (code ? method != LZMA : method != NRV2B && method != NRV2D && method != NRV2E))
        return "unsupported UPX format, method or filter";
    if (packed >= size - PACK_HEADER || packed < 2) return "truncated UPX stream";
    if (unpacked > 2 * CLE_CONVENTIONAL) return "UPX output exceeds conventional DOS memory";
    if (adler32(data, packed) != cle_u32(header + 12)) return "UPX packed data checksum mismatch";
    out->data = cle_alloc(unpacked);
    out->size = unpacked;
    Stream s = { .in = { .data = data, .size = packed } };
    const char *what = method == LZMA
        ? cle_lzma(data + 2, packed - 2, data[1] & 15, data[1] >> 4, data[0] & 7, out->data, unpacked)
        : expand(&s, method, out->data, unpacked, &length);
    if (what) return what;
    if (length != unpacked) return "UPX output is shorter than its declared size";
    if (adler32(out->data, unpacked) != cle_u32(header + 8)) return "UPX unpacked data checksum mismatch";
    unsigned flags = header[size - 1];
    if (!(flags & NO_FIXUPS) && (what = relocate(out))) return what;
    if (out->size > CLE_CONVENTIONAL) return "UPX output exceeds conventional DOS memory";
    if (!code) {
        size_t trailer = 1;
        for (unsigned left = flags & HEADER_WORDS; left; left &= left - 1) trailer += 2;
        code = data + packed;
        code_size = size - PACK_HEADER - packed;
        if (code_size < trailer) return "truncated UPX loader";
        code_size -= trailer;
    }
    return read_entry(code, code_size, flags & FAR_JUMP, out);
}

static const char *unpack_lzma(const uint8_t *body, size_t size, size_t entry, struct cle_image *out)
{
    enum { PSP = 0x100, LOADER_LIMIT = 0x4000 };
    size_t at = cle_u16(body + entry + 8), length;
    if (at < PSP || at - PSP >= size) return "truncated UPX loader";
    uint8_t *loader = cle_alloc(LOADER_LIMIT);
    Stream s = { .in = { .data = body, .size = size, .at = at - PSP }, .wide = true };
    const char *what = expand(&s, NRV2B, loader, LOADER_LIMIT, &length);
    size_t header = (s.in.at + PACK_HEADER + 15) / 16 * 16 - PACK_HEADER;
    if (header + 16 + PACK_HEADER < size && memcmp(body + header, "UPX!", 4)) header += 16;
    if (!what && (header + PACK_HEADER >= size || memcmp(body + header, "UPX!", 4))) what = "missing UPX header";
    if (!what) what = unpack(body + header, size - header, loader, length, out);
    free(loader);
    return what;
}

enum cle_unpack_result cle_unpack_upx(const uint8_t *body, size_t size, size_t entry, struct cle_image *out, char error[CLE_ERROR])
{
    enum { MAGIC = 0x35 };
    if (entry + 2 < size && !memcmp(body + entry, "\xf9\x9c", 2)) entry += 2;
    if (entry >= size || size - entry < MAGIC + PACK_HEADER) return CLE_NOT_PACKED;
    const uint8_t *stub = body + entry;
    const char *what;
    if (!memcmp(stub, "\x16\x07\xbb\x00\x80\x31\xc9\xbe", 8) && !memcmp(stub + 10, "\xbf\x10\x00\xbd\xff\xff", 6))
        what = unpack_lzma(body, size, entry, out);
    else if (!memcmp(stub + 6, "\x89\xf7\x1e\xa9\xb5\x80", 6) && !memcmp(stub + MAGIC, "UPX!", 4))
        what = unpack(stub + MAGIC, size - entry - MAGIC, NULL, 0, out);
    else
        return CLE_NOT_PACKED;
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}
