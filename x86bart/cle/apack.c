#include <stdarg.h>
#include <stdbool.h>
#include "internal.h"

#define COM_ORIGIN 0x100u
#define IMAGE_LIMIT (CLE_CONVENTIONAL + 0x200u)

typedef struct {
    const uint8_t *data;
    size_t size, at;
} Code;

typedef struct cle_stream Stream;

enum token { LITERAL, MATCH, REPEAT, SHORT, ZERO, END };
enum call_walk { CALL_SEARCH, CALL_REWRITE, CALL_END };
enum tail_step {
    TAIL_SET_REGISTER, TAIL_CALLS_IN_RANGE, TAIL_N_CALLS, TAIL_OPEN_TABLE, TAIL_RELOCATE, TAIL_RELOCATE_CALLS, TAIL_FIXUP,
    TAIL_NEAR_EXIT, TAIL_FAR_EXIT, TAIL_UNKNOWN,
};

typedef struct {
    bool com;
    size_t base;
    unsigned address, stream, bias;
    unsigned near_code, near_limit, distance_add;
    bool invert, one_more, two_more;
} Stub;

typedef struct {
    unsigned opcode, segments, last, count, value, ip, cs, call, mask;
    size_t base;
} Tail;

static bool match_code(Code *c, const char *pattern, ...)
{
    size_t at = c->at;
    va_list out;
    va_start(out, pattern);
    bool same = true;
    while (same && *pattern) {
        unsigned width = *pattern == 'w' ? 2 : 1;
        if (at > c->size || c->size - at < width) { same = false; break; }
        const uint8_t *code = c->data + at;
        at += width;
        if (*pattern == 'w' || *pattern == 'n') {
            *va_arg(out, unsigned *) = width == 2 ? cle_u16(code) : *code;
            pattern++;
        } else if (*pattern == '.') {
            pattern++;
        } else {
            const char digits[] = { pattern[0], pattern[1], 0 };
            same = *code == strtoul(digits, NULL, 16);
            pattern += 2;
        }
    }
    va_end(out);
    if (same) c->at = at;
    return same;
}

static bool match_com_head(Code *c, Stub *s)
{
    unsigned skip;
    s->base = 0;
    s->address = COM_ORIGIN;
    if (match_code(c, "be0d01bf007f8bcffc57f3a4c3bf000157")) {
        s->base = 13;
        s->address = 0x7f00;
        match_code(c, "57");
        return match_code(c, "bew", &s->stream);
    }
    if (match_code(c, "8cc805w8ec0598ed051bewbf00015057fc", &skip, &s->stream)) return true;
    return match_code(c, "8cc880c4108ec0fcb9wbe00018bfe57f3a55fbew06", &skip, &s->stream)
        && (match_code(c, "682001") || match_code(c, "ba210152")) && match_code(c, "1e078ed8cb0657");
}

static bool match_exe_head(Code *c, Stub *s)
{
    unsigned skip, segment, offset = 0;
    match_code(c, "1e06");
    if (match_code(c, "8cc88ed805w8ec0", &s->bias)) {
        match_code(c, "50");
        if (!match_code(c, "bew33fffc", &s->stream)) return false;
        match_code(c, "8cc82e0106w", &skip);
        return true;
    }
    if (match_code(c, "0e1f0e07bewbf007f8bcffc57f3a4", &skip)) {
        s->base = skip;
        s->address = 0x7f00;
        match_code(c, "8cc80106w", &skip);
        return match_code(c, "c333ffbew", &s->stream);
    }
    if (!match_code(c, "8ccbbaw03dafc33f633ff4b8edb8d87w8ec0b90800f3a54a75eb8ec38ed833ffbew05w0e50",
              &skip, &skip, &s->stream, &segment)
        || !(match_code(c, "6an", &offset) || match_code(c, "b2n52", &offset) || match_code(c, "51")))
        return false;
    match_code(c, "40");
    match_code(c, "8cc8");
    if (!match_code(c, "cb")) return false;
    s->base = segment * 16u;
    c->at = s->base + offset;
    match_code(c, "2e0106w", &skip);
    return true;
}

static bool match_decoder(Code *c, Stub *s)
{
    unsigned bits;
    if (!match_code(c, "b280bdw", &bits)) return false;
    match_code(c, "33c9");
    if (!match_code(c, "50")) return false;
    s->invert = match_code(c, "acf6d0aa");
    if (!s->invert && !match_code(c, "a4")) return false;
    if (match_code(c, "bb1000")) {
        match_code(c, "3bf376072bf38cd8408ed8");
        if (!match_code(c, "b8fff73bf8760923f88cc00580008ec0")) match_code(c, "b8ffef3bf8760823f88cc0fec48ec0");
    }
    if (!match_code(c, "ffd573.ffd54173.ffd5")) return false;
    match_code(c, "bb1000");
    if (!match_code(c, "72.ffd512db73fa75.93eb.b701ffd512ff72.ffd572f6ffd513c9ffd572f880ef0372.8a1c46")) return false;
    bool plain = match_code(c, "7304d0eb1acf") || match_code(c, "7305d0eb1acf43");
    s->distance_add = plain && c->data[c->at - 1] == 0x43;
    s->two_more = match_code(c, "80ff7d730b");
    s->one_more = match_code(c, "80ff0573.");
    if (match_code(c, "80ffn7302", &s->near_limit)) s->near_limit = s->near_limit * 256 - 1;
    else if (!match_code(c, "83fbn7702", &s->near_limit) && !match_code(c, "81fbw7702", &s->near_limit)) return false;
    if (!match_code(c, "414158a85b53f7db") || !(match_code(c, "268a01aae2fa") || match_code(c, "8a01aae2fb")) || !match_code(c, "eb."))
        return false;
    if (c->at - s->base + s->address != bits || !match_code(c, "02d27504ac9212d2c3")) return false;
    if (plain) return true;
    if (!match_code(c, "bbwffd512db7406ffd57302d0efffd513db73fa", &s->near_code)) return false;
    s->distance_add = match_code(c, "43");
    return match_code(c, "ffd51acdeb.");
}

static unsigned bit(Stream *s)
{
    if (s->state == CLE_REFILL) cle_load(s, cle_byte(s), 8);
    return cle_high_bit(s, 8);
}

static enum token next_token(const Stub *stub, Stream *s, size_t *run, size_t *distance)
{
    if (!bit(s)) return LITERAL;
    *run = 1;
    if (!bit(s)) {
        unsigned high = 1;
        do {
            high = high * 2 + bit(s);
            if (high > 0xff) return END;
        } while (bit(s));
        do *run = *run * 2 + bit(s); while (bit(s) && *run < IMAGE_LIMIT);
        if (high < 3) return REPEAT;
        high -= 3;
        *distance = high * 256u + cle_byte(s);
        if (*distance <= stub->near_limit || (stub->two_more && high >= 0x7d)) *run += 2;
        else if (stub->one_more && high >= 5) ++*run;
        return MATCH;
    }
    if (bit(s)) {
        if (stub->near_code) {
            unsigned value = bit(s), marker = stub->near_code;
            if (value && bit(s)) marker >>= 1;
            for (value |= marker; value < 0x10000; ) value = value * 2 + bit(s);
            *distance = value & 0xffff;
            *run -= bit(s);
        } else {
            unsigned value = cle_byte(s);
            *distance = value >> 1;
            *run -= value & 1;
        }
        *distance += stub->distance_add;
        *run += 2;
        return MATCH;
    }
    *distance = 0;
    for (int i = 0; i < 4; i++) *distance = *distance * 2 + bit(s);
    return *distance ? SHORT : ZERO;
}

static const char *expand(const Stub *stub, Stream *s, struct cle_image *out)
{
    size_t n = 0, last = 0, run = 0, distance = 0;
    out->data = cle_alloc(IMAGE_LIMIT);
    for (enum token token = LITERAL;; token = next_token(stub, s, &run, &distance)) {
        switch (token) {
        case LITERAL:
            if (cle_truncated(s)) return "truncated aPACK stream";
            if (n == IMAGE_LIMIT) return "aPACK output exceeds conventional DOS memory";
            out->data[n++] = (uint8_t)(cle_byte(s) ^ (stub->invert ? 0xff : 0));
            break;
        case ZERO:
            if (n == IMAGE_LIMIT) return "aPACK output exceeds conventional DOS memory";
            out->data[n++] = 0;
            break;
        case MATCH:
        case REPEAT:
        case SHORT:
            if (token == MATCH) last = distance;
            if (token == REPEAT) distance = last;
            if (cle_truncated(s)) return "truncated aPACK stream";
            if (!distance || distance > n) return "invalid aPACK match distance";
            if (run > IMAGE_LIMIT - n) return "aPACK output exceeds conventional DOS memory";
            for (; run; run--, n++) out->data[n] = out->data[n - distance];
            break;
        case END:
            out->size = n;
            return cle_truncated(s) ? "truncated aPACK stream" : NULL;
        }
    }
}

static bool make_relative(struct cle_image *out, size_t at, unsigned offset)
{
    if (at + 2 > out->size) return false;
    unsigned value = cle_u16(out->data + at) - offset;
    out->data[at] = (uint8_t)value;
    out->data[at + 1] = (uint8_t)(value >> 8);
    return true;
}

static bool restore_calls_in_range(struct cle_image *out, unsigned opcode, unsigned segments, unsigned last)
{
    for (size_t base = 0; segments & 0xffff; segments <<= 1, base += 0x10000) {
        if (!(segments & 0x8000)) continue;
        unsigned left = segments & 0x7fff ? 0xffff : last, at = 0;
        for (enum call_walk walk = left ? CALL_SEARCH : CALL_END; walk != CALL_END;) {
            switch (walk) {
            case CALL_SEARCH:
                if (base + at >= out->size) return false;
                left--;
                walk = out->data[base + at++] == opcode ? CALL_REWRITE : CALL_SEARCH;
                break;
            case CALL_REWRITE:
                if (!make_relative(out, base + at, at)) return false;
                at += 2;
                left = left > 2 ? left - 2 : 0;
                walk = CALL_SEARCH;
                break;
            case CALL_END:
                break;
            }
            if (!left) walk = CALL_END;
        }
    }
    return true;
}

static bool restore_n_calls(struct cle_image *out, unsigned origin, unsigned opcode, unsigned mask, unsigned count)
{
    size_t at = 0;
    while (count) {
        if (at >= out->size) return false;
        if ((out->data[at++] & mask) != opcode) continue;
        if (!make_relative(out, at, origin + (unsigned)at)) return false;
        at += 2;
        count--;
    }
    return true;
}

static enum cle_walk next_relocation(Stream *s, unsigned left, unsigned *code, unsigned *step)
{
    if (!left) return CLE_WALK_END;
    *code = *step = cle_byte(s);
    if (!*step) *step = cle_word(s);
    return *step || cle_truncated(s) ? CLE_WALK_STEP : CLE_WALK_SEGMENT;
}

static bool relocations(Stream *s, struct cle_image *out, unsigned count, bool far_calls)
{
    size_t at = 0;
    unsigned code, step;
    for (enum cle_walk walk; (walk = next_relocation(s, count, &code, &step)) != CLE_WALK_END;) {
        if (walk == CLE_WALK_SEGMENT) {
            at += 0x10000;
            continue;
        }
        if (code == 1 && far_calls) {
            at += 2;
            while (at < out->size && out->data[at] != 0x9a) at++;
            step = 3;
        }
        at += step;
        if (cle_truncated(s) || at + 2 > out->size) return false;
        cle_push(out, (uint32_t)at);
        count--;
    }
    return true;
}

static enum tail_step next_tail_step(Code *c, bool com, Tail *t)
{
    static const char *const plumbing[] = {
        "5706", "8bd8", "8ed8", "8cc8", "8ccb", "8bd3", "8bda", "33f6", "33ff", "be0001", "eb03", "8ed033e4",
        "06", "07", "1e", "1f", "53", "56", "57", "58", "5a", "5b", "5e", "93", "fa", "fb",
    };
    if (match_code(c, "8ec333ffb9wf2aee30726293daf49e0f5", &t->last)
        || match_code(c, "80c7108ec333ffb9ffff03d273f27503b9wf2aee30726293daf49e0f585d275de", &t->last)
        || match_code(c, "80c7108ec333ffb9ffff03d273f2f2aee30726293daf49e0f585d275e3"))
        return match_code(c, "c3") ? TAIL_SET_REGISTER : TAIL_CALLS_IN_RANGE;
    if (match_code(c, "e8.ff")) return TAIL_CALLS_IN_RANGE;
    if (match_code(c, "48")) {
        t->opcode--;
        return TAIL_SET_REGISTER;
    }
    if (match_code(c, "5e81eew", &t->value) || match_code(c, "8db5w", &t->value)) {
        if (c->data[c->at - 3] != 0xee) t->value = 0x10000 - t->value;
        return TAIL_OPEN_TABLE;
    }
    if (match_code(c, "ac25ff007501ad03f8730380c6108ec226011de2eb")
        || match_code(c, "ac25ff00750aad85c0750580c610ebf003f8730380c6108ec226011de2e2")
        || match_code(c, "ac25ff007501ad03f8011de2f3"))
        return TAIL_RELOCATE;
    if ((match_code(c, "33c0ac3c017715740aad85c0750e80c610ebef474726803d9a75f9af")
         || match_code(c, "33c0ac3c01770d750a474726803d9a75f9afa8ad"))
        && (match_code(c, "03f88bc783e70fc1e80403d08ec226011de2.")
            || match_code(c, "03f88bc783e70fd3e803d08ec226011d4d75.")))
        return TAIL_RELOCATE_CALLS;
    if (match_code(c, "8dbfw8edf", &t->value)) {
        t->base = t->value * 16u;
        return TAIL_SET_REGISTER;
    }
    if (match_code(c, "0106w", &t->value)) return TAIL_FIXUP;
    if (match_code(c, "ac24fe3ce875f92934ade2f4")) {
        t->call = 0xe8;
        t->mask = 0xfe;
        return TAIL_N_CALLS;
    }
    if (match_code(c, "ac3cn75fb2934ade2f6", &t->opcode)) {
        t->call = t->opcode;
        t->mask = 0xff;
        return TAIL_N_CALLS;
    }
    if (com ? match_code(c, "c3") || match_code(c, "cb") : match_code(c, "e9w", &t->value)) return TAIL_NEAR_EXIT;
    if (match_code(c, "eaww", &t->ip, &t->cs)) return TAIL_FAR_EXIT;
    if (match_code(c, "b0n", &t->opcode) || match_code(c, "baw", &t->segments) || match_code(c, "b9w", &t->count)
        || match_code(c, "bdwb104", &t->count) || match_code(c, "b1n", &t->count) || match_code(c, "05w", &t->value)
        || match_code(c, "8ed0bcw", &t->value))
        return TAIL_SET_REGISTER;
    for (size_t i = 0; i < sizeof plumbing / sizeof *plumbing; i++)
        if (match_code(c, plumbing[i])) return TAIL_SET_REGISTER;
    return TAIL_UNKNOWN;
}

static const char *run_stub_tail(Code *c, const Stub *stub, Stream *s, struct cle_image *out)
{
    static const char bad[] = "aPACK fixup outside the image";
    Tail t = { .segments = 0x8000, .last = 0xffff };
    size_t end = out->size;
    for (;;) {
        enum tail_step step = next_tail_step(c, stub->com, &t);
        switch (step) {
        case TAIL_SET_REGISTER:
            break;
        case TAIL_CALLS_IN_RANGE:
            if (!restore_calls_in_range(out, t.opcode, t.segments, t.last)) return bad;
            break;
        case TAIL_N_CALLS:
            if (!restore_n_calls(out, stub->com ? COM_ORIGIN : 0, t.call, t.mask, t.count)) return bad;
            break;
        case TAIL_OPEN_TABLE:
            if (t.value > end) return bad;
            out->size = end - t.value;
            *s = (Stream){ .data = out->data, .size = end, .at = out->size };
            break;
        case TAIL_RELOCATE:
        case TAIL_RELOCATE_CALLS:
            if (!relocations(s, out, t.count, step == TAIL_RELOCATE_CALLS)) return bad;
            break;
        case TAIL_FIXUP:
            if (t.base + t.value + 2 > out->size) return bad;
            cle_push(out, (uint32_t)(t.base + t.value));
            break;
        case TAIL_NEAR_EXIT:
            out->ip = (uint16_t)(stub->com ? COM_ORIGIN : c->at - stub->base + stub->address + t.value);
            return NULL;
        case TAIL_FAR_EXIT:
            out->ip = (uint16_t)t.ip;
            out->cs = (uint16_t)(t.cs - stub->bias);
            return NULL;
        case TAIL_UNKNOWN:
            return "unsupported aPACK depacker";
        }
    }
}

enum cle_unpack_result cle_unpack_apack(const uint8_t *data, size_t size, bool com, struct cle_image *out, char error[CLE_ERROR])
{
    Code c = { .data = data, .size = size };
    Stub stub = { .com = com };
    if (!(com ? match_com_head : match_exe_head)(&c, &stub) || !match_decoder(&c, &stub)) return CLE_NOT_PACKED;
    Stream s = { .data = data, .size = size, .at = stub.stream };
    if (stub.address) s.at = stub.stream - stub.address + stub.base;
    const char *what = expand(&stub, &s, out);
    if (!what) what = run_stub_tail(&c, &stub, &s, out);
    if (!what && com && out->size > 0x10000 - COM_ORIGIN) what = "aPACK output does not fit a COM segment";
    if (!what) return CLE_UNPACKED;
    cle_image_free(out);
    cle_fail(error, what);
    return CLE_UNPACK_REJECTED;
}
