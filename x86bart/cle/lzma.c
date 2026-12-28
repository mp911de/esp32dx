#include <stdbool.h>
#include "internal.h"

enum { POSITIONS = 16, SLOTS = 64, FULL_DISTANCES = 128, FIRST_MODELED = 4, FIRST_DIRECT = 14 };
enum { ALIGN_BITS = 4, SHORTEST = 2, HALF = 1024 };
enum state {
    LITERAL_LITERAL, MATCH_LITERAL_LITERAL, REPEAT_LITERAL_LITERAL, SHORT_LITERAL_LITERAL,
    MATCH_LITERAL, REPEAT_LITERAL, SHORT_LITERAL,
    LITERAL_MATCH, LITERAL_REPEAT, LITERAL_SHORT,
    MATCH_MATCH, MATCH_REPEAT,
    STATES,
};
enum guide { FOLLOWS_MATCH, DIVERGED };

typedef struct {
    uint16_t choice[2], low[POSITIONS][8], middle[POSITIONS][8], high[256];
} Lengths;

typedef struct {
    uint16_t match[STATES][POSITIONS], repeat[STATES], other[STATES], third[STATES], fourth[STATES];
    uint16_t longer[STATES][POSITIONS], slot[4][SLOTS], distance[1 + FULL_DISTANCES - FIRST_DIRECT];
    uint16_t align[1 << ALIGN_BITS];
    Lengths first, again;
    uint16_t literal[];
} Model;

typedef struct {
    struct cle_stream in;
    uint32_t range, code;
} Coder;

static void shift(Coder *c)
{
    c->code = c->code << 8 | cle_byte(&c->in);
}

static void normalize(Coder *c)
{
    if (c->range >> 24) return;
    c->range <<= 8;
    shift(c);
}

static unsigned bit(Coder *c, uint16_t *chance)
{
    normalize(c);
    uint32_t bound = (c->range >> 11) * *chance;
    if (c->code < bound) {
        c->range = bound;
        *chance += (2048 - *chance) >> 5;
        return 0;
    }
    c->range -= bound;
    c->code -= bound;
    *chance -= *chance >> 5;
    return 1;
}

static uint32_t read_direct_bits(Coder *c, unsigned count)
{
    uint32_t value = 0;
    while (count--) {
        normalize(c);
        c->range >>= 1;
        unsigned one = c->code >= c->range;
        if (one) c->code -= c->range;
        value = value * 2 + one;
    }
    return value;
}

static unsigned read_tree(Coder *c, uint16_t *chance, unsigned bits)
{
    unsigned node = 1;
    for (unsigned i = 0; i < bits; i++) node = node * 2 + bit(c, chance + node);
    return node - (1u << bits);
}

static unsigned read_reverse_tree(Coder *c, uint16_t *chance, unsigned bits)
{
    unsigned node = 1, value = 0;
    for (unsigned i = 0; i < bits; i++) {
        unsigned one = bit(c, chance + node);
        node = node * 2 + one;
        value |= one << i;
    }
    return value;
}

static unsigned length(Coder *c, Lengths *l, unsigned position)
{
    if (!bit(c, &l->choice[0])) return read_tree(c, l->low[position], 3);
    if (!bit(c, &l->choice[1])) return 8 + read_tree(c, l->middle[position], 3);
    return 16 + read_tree(c, l->high, 8);
}

static uint32_t distance(Coder *c, Model *m, unsigned run)
{
    unsigned slot = read_tree(c, m->slot[run < 3 ? run : 3], 6);
    if (slot < FIRST_MODELED) return slot;
    unsigned bits = (slot >> 1) - 1;
    uint32_t base = (2u | (slot & 1)) << bits;
    if (slot < FIRST_DIRECT) return base + read_reverse_tree(c, m->distance + base - slot, bits);
    base += read_direct_bits(c, bits - ALIGN_BITS) << ALIGN_BITS;
    return base + read_reverse_tree(c, m->align, ALIGN_BITS);
}

static unsigned literal(Coder *c, uint16_t *chance, unsigned matched, enum guide guide)
{
    unsigned symbol = 1;
    while (symbol < 0x100) {
        unsigned expected = matched >> 7 & 1, actual;
        switch (guide) {
        case FOLLOWS_MATCH:
            matched <<= 1;
            actual = bit(c, chance + ((1 + expected) << 8) + symbol);
            symbol = symbol * 2 + actual;
            if (actual != expected) guide = DIVERGED;
            break;
        case DIVERGED:
            symbol = symbol * 2 + bit(c, chance + symbol);
            break;
        }
    }
    return symbol & 0xff;
}

static uint32_t take_repeat_distance(Coder *c, Model *m, enum state state, uint32_t back[4])
{
    unsigned which = !bit(c, &m->third[state]) ? 1 : 2 + bit(c, &m->fourth[state]);
    uint32_t chosen = back[which];
    memmove(back + 1, back, which * sizeof *back);
    return chosen;
}

static const char *decode(Coder *c, Model *m, unsigned lc, unsigned lp, unsigned pb, uint8_t *out, size_t size)
{
    static const enum state after_literal[STATES] = {
        [MATCH_LITERAL] = MATCH_LITERAL_LITERAL,
        [REPEAT_LITERAL] = REPEAT_LITERAL_LITERAL,
        [SHORT_LITERAL] = SHORT_LITERAL_LITERAL,
        [LITERAL_MATCH] = MATCH_LITERAL,
        [LITERAL_REPEAT] = REPEAT_LITERAL,
        [LITERAL_SHORT] = SHORT_LITERAL,
        [MATCH_MATCH] = MATCH_LITERAL,
        [MATCH_REPEAT] = REPEAT_LITERAL,
    };
    uint32_t back[4] = {0};
    enum state state = LITERAL_LITERAL;
    for (size_t n = 0; n < size;) {
        if (cle_truncated(&c->in)) return "truncated LZMA stream";
        unsigned position = n & ((1u << pb) - 1), run = 1;
        bool literals = state < LITERAL_MATCH;
        if (!bit(c, &m->match[state][position])) {
            unsigned context = (unsigned)(n & ((1u << lp) - 1)) << lc | (n ? out[n - 1] : 0u) >> (8 - lc);
            unsigned matched = literals ? 0 : out[n - back[0] - 1];
            out[n++] = (uint8_t)literal(c, m->literal + 0x300 * context, matched,
                                        literals ? DIVERGED : FOLLOWS_MATCH);
            state = after_literal[state];
            continue;
        }
        if (!bit(c, &m->repeat[state])) {
            memmove(back + 1, back, 3 * sizeof *back);
            run = SHORTEST + length(c, &m->first, position);
            back[0] = distance(c, m, run - SHORTEST);
            state = literals ? LITERAL_MATCH : MATCH_MATCH;
        } else {
            bool other = bit(c, &m->other[state]);
            if (!other && !bit(c, &m->longer[state][position])) {
                state = literals ? LITERAL_SHORT : MATCH_REPEAT;
            } else {
                if (other) back[0] = take_repeat_distance(c, m, state, back);
                run = SHORTEST + length(c, &m->again, position);
                state = literals ? LITERAL_REPEAT : MATCH_REPEAT;
            }
        }
        if (back[0] >= n) return "invalid LZMA match distance";
        if (run > size - n) return "LZMA output exceeds its declared size";
        for (; run; run--, n++) out[n] = out[n - back[0] - 1];
    }
    return cle_truncated(&c->in) ? "truncated LZMA stream" : NULL;
}

const char *cle_lzma(const uint8_t *data, size_t size, unsigned lc, unsigned lp, unsigned pb, uint8_t *out,
                     size_t unpacked)
{
    if (lc > 8 || lp > 4 || pb > 4) return "invalid LZMA properties";
    size_t count = sizeof(Model) / sizeof(uint16_t) + ((size_t)0x300 << (lc + lp));
    uint16_t *chance = (uint16_t *)cle_alloc(count * sizeof *chance);
    for (size_t i = 0; i < count; i++) chance[i] = HALF;
    Coder c = { .in = { .data = data, .size = size }, .range = 0xffffffff };
    for (int i = 0; i < 5; i++) shift(&c);
    const char *what = decode(&c, (Model *)chance, lc, lp, pb, out, unpacked);
    free(chance);
    return what;
}
