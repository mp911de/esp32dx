#include <stdbool.h>
#include "internal.h"

#define HISTORY 0x100u
#define SYMBOLS 272u
#define LONGEST 16u

typedef struct cle_stream Stream;

enum block { BLOCK_TABLES, BLOCK_SYMBOLS, BLOCK_NEXT, BLOCK_END };

typedef struct {
    unsigned count[LONGEST + 1];
    uint16_t symbol[SYMBOLS];
} Table;

static unsigned bits(Stream *s, unsigned count)
{
    unsigned value = 0;
    for (unsigned i = 0; i < count; i++) {
        if (s->state == CLE_REFILL) cle_load(s, cle_byte(s), 8);
        if (cle_truncated(s)) return 0;
        value |= (s->bits & 1) << i;
        s->bits >>= 1;
        cle_spend_bit(s);
    }
    return value;
}

static bool build_table(Table *table, const uint8_t *length, unsigned symbols)
{
    *table = (Table){0};
    unsigned n = 0, used = 0;
    for (unsigned size = 1; size <= LONGEST; size++)
        for (unsigned symbol = symbols; symbol--;)
            if (length[symbol] == size) {
                table->symbol[n++] = (uint16_t)symbol;
                table->count[size]++;
                used += 1u << (LONGEST - size);
            }
    return used == 1u << LONGEST;
}

static unsigned decode(Stream *s, const Table *table)
{
    unsigned code = 0, first = 0, index = 0;
    for (unsigned size = 1; size <= LONGEST; size++) {
        code = code * 2 + bits(s, 1);
        first *= 2;
        if (code - first < table->count[size]) return table->symbol[index + code - first];
        index += table->count[size];
        first += table->count[size];
    }
    s->state = CLE_TRUNCATED;
    return 0;
}

static bool read_table(Stream *s, Table *table, unsigned symbols)
{
    enum { SIZES = 19 };
    uint8_t length[SYMBOLS] = {0};
    unsigned unused = bits(s, 5);
    for (unsigned i = 0; i + unused < SIZES; i++) {
        unsigned size = bits(s, 3);
        while (size >= 7 && size <= LONGEST && bits(s, 1)) size++;
        length[i] = (uint8_t)size;
    }
    if (!build_table(table, length, SIZES)) return false;
    memset(length, 0, sizeof length);
    unused = bits(s, 9);
    for (unsigned i = 0; i + unused < symbols;) {
        unsigned size = decode(s, table);
        if (size == 1) i += bits(s, 4) + 3;
        else if (size == 2) i += bits(s, 9) + 20;
        else length[i++] = (uint8_t)(size ? size - 2 : 0);
    }
    return build_table(table, length, symbols) && !cle_truncated(s);
}

static enum cle_token next_token(Stream *s, const Table *symbols, const Table *lengths, unsigned *symbol, unsigned *run,
                                 size_t *distance)
{
    *symbol = decode(s, symbols);
    if (*symbol < 256) return CLE_LITERAL;
    *distance = *symbol - 256;
    if (*distance > 1) {
        unsigned width = (unsigned)*distance - 1, low = bits(s, width);
        if (low == 0x3fff) return CLE_END;
        *distance = (1u << width) + low;
    }
    ++*distance;
    *run = decode(s, lengths) + 3;
    return CLE_MATCH;
}

static const char *expand(Stream *s, uint8_t *out, size_t limit, size_t *length)
{
    static const char damaged[] = "damaged AINEXE stream", large[] = "AINEXE output exceeds conventional DOS memory";
    Table symbols, lengths;
    size_t n = HISTORY, distance = 0;
    unsigned symbol, run = 0;
    limit += HISTORY;
    bits(s, 1);
    for (enum block block = BLOCK_TABLES; block != BLOCK_END;) {
        switch (block) {
        case BLOCK_TABLES:
            if (!read_table(s, &symbols, SYMBOLS) || !read_table(s, &lengths, 254)) return damaged;
            block = BLOCK_SYMBOLS;
            break;
        case BLOCK_SYMBOLS:
            switch (next_token(s, &symbols, &lengths, &symbol, &run, &distance)) {
            case CLE_LITERAL:
                if (cle_truncated(s)) return damaged;
                if (n == limit) return large;
                out[n++] = (uint8_t)symbol;
                break;
            case CLE_MATCH:
                if (cle_truncated(s) || distance > n) return damaged;
                if (run > limit - n) return large;
                for (; run; run--, n++) out[n] = out[n - distance];
                break;
            case CLE_CONTROL:
                break;
            case CLE_END:
                block = BLOCK_NEXT;
                break;
            }
            break;
        case BLOCK_NEXT:
            block = bits(s, 1) ? BLOCK_END : BLOCK_TABLES;
            break;
        case BLOCK_END:
            break;
        }
    }
    *length = n - HISTORY;
    return cle_truncated(s) ? damaged : NULL;
}

static const char *unpack(const uint8_t *stub, size_t size, uint8_t *work, struct cle_image *out)
{
    if (size < 0x7f || memcmp(stub + 0x79, "\xc7\x06\x06\xbe", 4)) return "unsupported AINEXE decompressor";
    size_t table = cle_u16(stub + 0x12) * 16u + cle_u16(stub + 0x10), length;
    if (table >= size) return "AINEXE relocations outside the file";
    Stream s = { .data = stub, .size = table, .at = cle_u16(stub + 0x7d) };
    const char *what = expand(&s, work, CLE_CONVENTIONAL, &out->size);
    if (what) return what;
    out->data = cle_alloc(out->size);
    memcpy(out->data, work + HISTORY, out->size);
    if (stub[table]) {
        s = (Stream){ .data = stub, .size = size, .at = table + 1 };
        what = expand(&s, work, CLE_CONVENTIONAL, &length);
        if (what) return what;
        for (const uint8_t *at = work + HISTORY; length >= 4; at += 4, length -= 4)
            cle_push(out, cle_u16(at + 2) * 16u + cle_u16(at));
    }
    out->ip = (uint16_t)cle_u16(stub + 0xa);
    out->cs = (uint16_t)cle_u16(stub + 0xc);
    return NULL;
}

enum cle_unpack_result cle_unpack_ainexe(const uint8_t *body, size_t size, struct cle_image *out, char error[CLE_ERROR])
{
    uint8_t *work = cle_alloc(HISTORY + CLE_CONVENTIONAL);
    const char *what = unpack(body, size, work, out);
    free(work);
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}

enum cle_unpack_result cle_unpack_ainexe_image(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR])
{
    if (in->cs || in->ip != 20 || in->size < 4 || memcmp(in->data, "AIN2", 4)) return CLE_NOT_PACKED;
    return cle_unpack_ainexe(in->data, in->size, out, error);
}
