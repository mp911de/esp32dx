#include <stdbool.h>
#include "internal.h"

typedef struct cle_stream Stream;

typedef struct {
    int16_t symbol[1 << 10];
} Table;

typedef struct {
    uint8_t code[1024];
    size_t size;
} Stub;

enum { ESCAPE_CODE = 0, FAR_PAIR_CODE = 1, ZERO_CODE = 255 };
enum token { LITERAL, MATCH, FAR_PAIR, ZERO, CONTROL, UNSUPPORTED, END };

static void clear(Table *table)
{
    for (size_t i = 0; i < sizeof table->symbol / sizeof *table->symbol; i++) table->symbol[i] = -1;
}

static void fill_length_codes(Table *table, const char *patterns, unsigned first, unsigned count)
{
    clear(table);
    for (unsigned i = 0; i < count; i++) {
        unsigned node = 1;
        for (; *patterns && *patterns != ' '; patterns++) node = node * 2 + (*patterns == '1');
        patterns += *patterns == ' ';
        table->symbol[node] = (int16_t)(i + 1 < count ? first + i : ESCAPE_CODE);
    }
}

static void fill_offset_codes(Table *table, bool dense)
{
    static const struct { unsigned start, stop, width, value; } groups[2][4] = {
        {{1, 3, 4, 0}, {3, 7, 5, 4}, {7, 14, 6, 16}, {14, 32, 7, 46}},
        {{1, 2, 3, 0}, {2, 6, 5, 4}, {6, 12, 6, 16}, {12, 32, 7, 44}},
    };
    clear(table);
    table->symbol[3] = 0;
    for (size_t i = 0; i < 4; i++)
        for (unsigned symbol = groups[dense][i].start; symbol < groups[dense][i].stop; symbol++)
            table->symbol[(1u << groups[dense][i].width) + groups[dense][i].value + symbol - groups[dense][i].start] = (int16_t)symbol;
}

static unsigned decode(Stream *s, const Table *table)
{
    const unsigned limit = sizeof table->symbol / sizeof *table->symbol;
    unsigned node = 1;
    while (!cle_truncated(s)) {
        if (node < limit && table->symbol[node] >= 0) return (unsigned)table->symbol[node];
        unsigned next = cle_bit(s);
        if (node < limit) node = node * 2 + next;
    }
    return 0;
}

static enum token next_token(Stream *s, const Table *lengths, bool large, unsigned escaped, unsigned *run)
{
    if (!cle_bit(s)) return LITERAL;
    unsigned count;
    switch (*run = decode(s, lengths)) {
    case ZERO_CODE:
        return ZERO;
    case FAR_PAIR_CODE:
        *run = 2;
        return FAR_PAIR;
    case ESCAPE_CODE:
        count = cle_byte(s);
        if (count == 255) return END;
        if (count == 254 && large) return CONTROL;
        if (count >= 253) return UNSUPPORTED;
        *run = count + escaped;
        return MATCH;
    default:
        return MATCH;
    }
}

static size_t find(const uint8_t *data, size_t from, size_t to, const uint8_t *needle, size_t length)
{
    for (size_t at = from; at + length <= to; at++)
        if (!memcmp(data + at, needle, length)) return at;
    return 0;
}

static size_t locate(const Stub *stub, size_t from, const char *needle, size_t length)
{
    return find(stub->code, from, stub->size, (const uint8_t *)needle, length);
}

static bool descramble(Stub *stub)
{
    size_t at = 0x30;
    while (at < 0x60 && ((stub->code[at] | 1) != 0xb9 || stub->code[at + 3] != 0xbe)) at++;
    if (at == 0x60) return true;
    size_t op = at + 6;
    while (op < at + 40 && memcmp(stub->code + op, "\x03\xc2", 2) && memcmp(stub->code + op, "\x33\xc2", 2)
           && memcmp(stub->code + op, "\x33\xc3", 2)) op++;
    if (op == at + 40) return false;
    bool add = stub->code[op] == 0x03;
    unsigned count = cle_u16(stub->code + at + 1), last = cle_u16(stub->code + at + 4);
    if (!count-- || last < 0x100 + op + 2 * count || last - 0x100 + 2u > stub->size) return false;
    size_t end = last - 0x100;
    unsigned key = cle_u16(stub->code + (stub->code[0] == 0x50) + 4);
    for (; count; count--, end -= 2) {
        unsigned value = cle_u16(stub->code + end), plain = add ? value + key : value ^ key;
        stub->code[end] = (uint8_t)plain;
        stub->code[end + 1] = (uint8_t)(plain >> 8);
        key = value;
    }
    return true;
}

static bool stream_start(const Stub *stub, size_t *setup, size_t *start)
{
    const uint8_t *code = stub->code;
    size_t at = locate(stub, 0x40, "\xfd\x8c\xdb\x53", 4);
    if (at && at + 11 <= stub->size) {
        bool wide = code[at + 4] == 0x81;
        size_t next = at + (wide ? 8 : 7);
        next += code[next] == 0x90;
        if ((!wide && code[at + 4] != 0x83) || code[at + 5] != 0xc3 || memcmp(code + next, "\x03\xda", 2)) return false;
        int para = wide ? (int)cle_u16(code + at + 6) : (int8_t)code[at + 6];
        *setup = next + 2;
        *start = para > 16 ? (size_t)(para - 16) * 16 : 0;
        return *start != 0;
    }
    at = locate(stub, 0x40, "\x03\xf2\x8b\xca\xd1\xe9\xf3\xa5", 8);
    if (!at || code[at - 3] != 0xbe || cle_u16(code + at - 2) < 0x100) return false;
    *setup = at + 8;
    *start = cle_u16(code + at - 2) - 0x100 + 2;
    return true;
}

static Stub copy_stub(const uint8_t *code, size_t size)
{
    Stub stub = { .size = size < sizeof stub.code - 64 ? size : sizeof stub.code - 64 };
    memcpy(stub.code, code, stub.size);
    return stub;
}

static size_t beta_setup(const Stub *stub)
{
    return memcmp(stub->code, "\x2e\x8c\x1e", 3) ? 0 : locate(stub, 0, "\xfc\x8c\xc8\x2e\x2b\x06", 6);
}

bool cle_is_pklite_image(const struct cle_image *in)
{
    size_t entry = (in->cs * 16u + in->ip) & 0xfffff, setup, start;
    if (in->ip != 0x100 || entry >= in->size) return false;
    Stub stub = copy_stub(in->data + entry, in->size - entry);
    if (entry) return beta_setup(&stub);
    return stub.code[stub.code[0] == 0x50] == 0xb8 && descramble(&stub) && stream_start(&stub, &setup, &start);
}

static const char *expand(const uint8_t *packed, size_t length, size_t entry, unsigned version, Stream *s, bool *swapped, struct cle_image *out)
{
    static const uint8_t table_end[] = {
        0x01, 0x02, 0, 0, 0x03, 0x04, 0x05, 0x06, 0, 0, 0, 0, 0, 0, 0, 0, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d,
    };
    if (version & 0xc000) return "unsupported PKLITE version or flags";
    Stub stub = copy_stub(packed + entry, length - entry);
    size_t setup = 0, start = 0;
    if (entry) {
        if (!(setup = beta_setup(&stub))) return "unsupported PKLITE DOS entry";
        length = entry;
    } else {
        if (stub.code[stub.code[0] == 0x50] != 0xb8) return "unsupported PKLITE DOS entry";
        if (!descramble(&stub)) return "unknown PKLITE stub encoding";
        if (!stream_start(&stub, &setup, &start)) return "unknown PKLITE compressed stream setup";
        if (start >= length || start > stub.size) return "unsupported PKLITE codebook";
        stub.size = start;
    }
    bool large = version & 0x2000, extra = version & 0x1000;
    size_t table = find(stub.code, setup, stub.size, table_end, sizeof table_end);
    bool dense = !table;
    if (dense) {
        if (!locate(&stub, setup, "\x80\xeb\x21\x86\xdf\xfe\xc7\xac\x8a\xd8", 10)
            || !locate(&stub, setup, large ? "\xb1\x14\xac\x02\xc8" : "\xb1\x0a\xac\x02\xc8", 5))
            return "unsupported PKLITE codebook";
    } else if ((!entry && (start < table + sizeof table_end || start - table - sizeof table_end > 15)) || stub.code[table - 1] != (large ? 24 : 9))
        return "unsupported PKLITE codebook";
    if (extra != (locate(&stub, setup, "\xac\x32\xc2\xaa", 4) != 0))
        return "PKLITE literal decoder disagrees with flags";
    *swapped = extra && locate(&stub, setup, "\xad\x86\xe0\x97", 4);
    Table lengths, high_bytes;
    if (dense && large) {
        fill_length_codes(&lengths, "10 11 000 0101 0110 00110 00111 001000 001001 0100000 0100001 0100010 0100011 "
                        "01001000 01001001 01001010 010010110 010010111 010011", 2, 19);
        lengths.symbol[0x17] = FAR_PAIR_CODE;
        lengths.symbol[0x25] = ZERO_CODE;
    } else if (dense) {
        fill_length_codes(&lengths, "10 11 000 0100 0101 01110 011110 011111 0110", 2, 9);
        lengths.symbol[0x13] = FAR_PAIR_CODE;
        lengths.symbol[0x12] = ZERO_CODE;
    } else if (large)
        fill_length_codes(&lengths, "10 11 000 0010 0011 0100 01010 01011 01100 011010 011011 0111010 0111011 0111100 "
                        "01111010 01111011 01111100 011111010 011111011 011111100 011111101 011111110 011111111 "
                        "011100", 2, 24);
    else
        fill_length_codes(&lengths, "010 00 100 101 1100 1101 1110 1111 011", 2, 9);
    fill_offset_codes(&high_bytes, dense);
    *s = (Stream){ .data = packed, .size = length, .at = start };
    cle_load_word(s);
    out->data = cle_alloc(CLE_CONVENTIONAL + 0x200);
    size_t n = 0;
    for (enum token token = LITERAL; token != END;) {
        if (n > CLE_CONVENTIONAL) return "PKLITE output exceeds conventional DOS memory";
        unsigned run = 0, high = 1;
        token = next_token(s, &lengths, large, !large ? 10 : dense ? 20 : 25, &run);
        unsigned low = token == LITERAL ? cle_byte(s) : 0;
        if (cle_truncated(s)) return "truncated PKLITE stream";
        switch (token) {
        case LITERAL:
            out->data[n++] = (uint8_t)(low ^ (extra ? s->remaining : 0));
            break;
        case ZERO:
            out->data[n++] = 0;
            break;
        case MATCH:
            high = run == 2 ? 0 : decode(s, &high_bytes);
            __attribute__((fallthrough));
        case FAR_PAIR: {
            size_t distance = high * 256u + cle_byte(s);
            if (cle_truncated(s)) return "truncated PKLITE stream";
            if (!distance || distance > n + ((version & 0xfff) == 0x100)) return "invalid PKLITE match distance";
            if (run > CLE_CONVENTIONAL + 0x200 - n) return "PKLITE output exceeds conventional DOS memory";
            for (; run; run--, n++) out->data[n] = distance > n ? 0 : out->data[n - distance];
            break;
        }
        case UNSUPPORTED:
            return "unsupported PKLITE uncompressed region";
        case CONTROL:
        case END:
            break;
        }
    }
    out->size = n;
    return NULL;
}

static const char *unpack(const uint8_t *data, size_t size, size_t header, struct cle_image *out)
{
    unsigned version = cle_u16(data + 28);
    size_t length = size - header, entry = (cle_u16(data + 22) * 16u + cle_u16(data + 20)) & 0xfffff;
    if (cle_u16(data + 20) != 0x100 || entry >= length) return "unsupported PKLITE DOS entry";
    Stream s;
    bool swapped, extra = version & 0x1000;
    const char *what = expand(data + header, length, entry, version, &s, &swapped, out);
    if (what) return what;
    const size_t n = out->size;
    uint32_t segment = 0;
    unsigned count = 0;
    for (enum cle_walk walk = CLE_WALK_SEGMENT; walk != CLE_WALK_END;) {
        switch (walk) {
        case CLE_WALK_SEGMENT:
            count = extra ? cle_word(&s) : cle_byte(&s);
            if (cle_truncated(&s)) return "truncated PKLITE stream";
            walk = count == (extra ? 65535u : 0u) ? CLE_WALK_END : CLE_WALK_STEP;
            if (walk == CLE_WALK_STEP && !extra) segment = cle_word(&s);
            break;
        case CLE_WALK_STEP:
            if (count--) {
                unsigned offset = cle_word(&s);
                if (swapped) offset = (offset >> 8 | offset << 8) & 0xffff;
                uint32_t at = segment * 16u + offset;
                if (cle_truncated(&s)) return "truncated PKLITE stream";
                if (at + 2 > n) return "PKLITE fixup outside decoded image";
                cle_push(out, at);
            } else {
                if (extra) segment += 0xfff;
                walk = CLE_WALK_SEGMENT;
            }
            break;
        case CLE_WALK_END:
            break;
        }
    }
    unsigned ss = cle_word(&s), sp = cle_word(&s), cs = cle_word(&s), ip = cle_word(&s);
    if (cle_truncated(&s)) return "truncated PKLITE stream";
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

enum cle_unpack_result cle_unpack_pklite(const uint8_t *data, size_t size, size_t header, struct cle_image *out, char error[CLE_ERROR])
{
    const char *what = size < 30 ? "unsupported PKLITE version or flags" : unpack(data, size, header, out);
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}

enum cle_unpack_result cle_unpack_pklite_com(const uint8_t *data, size_t size, struct cle_image *out, char error[CLE_ERROR])
{
    const size_t searched = size < 0x60 ? size : 0x60;
    size_t name = find(data, 5, searched, (const uint8_t *)"PKLITE", 6);
    if (!name) name = find(data, 5, searched, (const uint8_t *)"PKlite", 6);
    if (!name || data[data[0] == 0x50] != 0xb8) return CLE_NOT_PACKED;
    Stream s;
    bool swapped;
    const char *what = expand(data, size, 0, cle_u16(data + name - 2), &s, &swapped, out);
    if (!what && out->size > 0xff00) what = "PKLITE output does not fit a COM segment";
    out->ip = 0x100;
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}
