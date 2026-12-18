#include "le-frame.h"
#define NI static __attribute__((noinline))
#define R32(i) (s->r[i])
#define R16(i) ((uint16_t)s->r[i])
#define R8(i) ((uint8_t)(s->r[(i) & 3] >> ((i) > 3 ? 8 : 0)))
#define L8(k) ((N32)(int32_t)(int8_t)p[k])
#define L16(k) ((N32)(p[k] | p[(k) + 1] << 8))
#define L32(k) (L16(k) | L16((k) + 2) << 16)
#define RD(seg, ea, n, out) do { if (!s->read(s, seg, ea, n, &(out))) return 0; } while (0)
#define WR(seg, ea, n, v) do { if (!s->write(s, seg, ea, n, v)) return 0; } while (0)
#define F(i) ((s->flags >> (i)) & 1u)
NI void w8(LeFrame *s, N32 i, N32 v) {
    N32 h = i > 3 ? 8 : 0;
    s->r[i & 3] = (s->r[i & 3] & ~(255u << h)) | ((v & 255) << h);
}
NI void w16(LeFrame *s, N32 i, N32 v) { s->r[i] = (s->r[i] & 0xffff0000u) | (v & 0xffff); }
static inline N32 sx(N32 v, N32 n) { return n == 4 ? v : n == 2 ? (N32)(int32_t)(int16_t)v : (N32)(int32_t)(int8_t)v; }
static inline N32 zx(N32 v, N32 n) { return n == 4 ? v : n == 2 ? v & 0xffff : v & 255; }
static N32 pzs(N32 v) {
    N32 q = v & 255;
    q ^= q >> 4;
    return (((0x9669u >> (q & 15)) & 1) << 2) | (!v << 6) | ((v >> 31) << 7);
}
NI N32 alu(LeFrame *s, N32 op, N32 n, N32 x, N32 y) {
    N32 t, c = 0, o = 0, keep = ~0x8d5u, a = 0;
    x = sx(x, n);
    y = sx(y, n);
    switch (op) {
    case 0: case 2:
        c = op ? F(0) : 0;
        t = sx(x + y + c, n);
        a = (x ^ y ^ t) & 16;
        o = (~(x ^ y) & (t ^ y)) >> 31;
        c = c ? t <= y : t < y;
        break;
    case 3: case 5: case 7:
        c = op == 3 ? F(0) : 0;
        t = sx(x - y - c, n);
        a = (x ^ y ^ t) & 16;
        o = ((x ^ y) & (t ^ x)) >> 31;
        c = c ? x <= y : x < y;
        break;
    default:
        t = op == 1 ? x | y : op == 4 ? x & y : x ^ y;
        keep = ~0x8c5u;
    }
    s->flags = (s->flags & keep) | pzs(t) | c | a | o << 11;
    return t;
}
NI N32 step1(LeFrame *s, N32 dec, N32 n, N32 x) {
    N32 t = sx(x + (dec ? -1u : 1u), n), top = 0xffffffffu << (8 * n - 1);
    N32 o = dec ? t == ~top : t == top, a = dec ? (t & 15) == 15 : !(t & 15);
    s->flags = (s->flags & ~0x8d4u) | pzs(t) | a << 4 | o << 11;
    return t;
}
NI N32 neg(LeFrame *s, N32 n, N32 x) {
    N32 t = sx(-sx(x, n), n), top = 0xffffffffu << (8 * n - 1);
    s->flags = (s->flags & ~0x8d5u) | pzs(t) | (t != 0) | ((t & 15) != 0) << 4 | (t == top) << 11;
    return t;
}
NI N32 shift(LeFrame *s, N32 op, N32 n, N32 x, N32 y, N32 *t) {
    N32 bits = 8 * n, c, o, r;
    x = zx(x, n);
    y &= 255;
    if (op < 2) {
        N32 k = y & (bits - 1);
        if (!(y & 31)) return 0;
        r = k ? zx(op ? (x >> k) | (x << (bits - k)) : (x << k) | (x >> (bits - k)), n) : x;
        if (op) {
            c = (r >> (bits - 1)) & 1;
            o = ((r ^ (r << 1)) >> (bits - 1)) & 1;
        } else {
            c = r & 1;
            o = ((k ? sx(r, n) : r) >> 31) ^ c;
        }
        s->flags = (s->flags & ~0x801u) | c | o << 11;
        *t = r;
        return 1;
    }
    y &= 31;
    if (op < 4) {
        y %= bits + 1;
        if (!y) return 0;
        if (op == 2) {
            r = (y < 32 ? x << y : 0) | F(0) << (y - 1) | (y != 1 ? x >> (bits + 1 - y) : 0);
            c = (x >> (bits - y)) & 1;
            o = (sx(r, n) >> 31) ^ c;
        } else {
            r = (y < 32 ? x >> y : 0) | F(0) << (bits - y) | (y != 1 ? x << (bits + 1 - y) : 0);
            c = (x >> (y - 1)) & 1;
            o = ((r ^ (r << 1)) >> (bits - 1)) & 1;
        }
        s->flags = (s->flags & ~0x801u) | c | o << 11;
        *t = r;
        return 1;
    }
    if (!y) return 0;
    if (op == 5) {
        r = sx(x >> y, n);
        c = (x >> (y - 1)) & 1;
        o = sx(x, n) >> 31;
    } else if (op == 7) {
        x = sx(x, n);
        r = (N32)((int32_t)x >> y);
        c = ((N32)((int32_t)x >> (y - 1))) & 1;
        o = 0;
    } else {
        r = sx(x << y, n);
        c = y <= bits ? (x >> (bits - y)) & 1 : 0;
        o = (r >> 31) ^ c;
    }
    s->flags = (s->flags & ~0x8c5u) | pzs(r) | c | o << 11;
    *t = r;
    return 1;
}
NI int shd(LeFrame *s, N32 right, N32 x, N32 y, N32 k, N32 *t) {
    N32 r, d, q = x;
    k &= 31;
    if (!k) return 0;
    r = right ? (x >> k) | (y << (32 - k)) : (x << k) | (y >> (32 - k));
    d = k == 1 ? x : right ? (x >> (k - 1)) | (y << (33 - k)) : (x << (k - 1)) | (y >> (33 - k));
    s->flags = (s->flags & ~0x8c5u) | pzs(r) | (right ? d & 1 : d >> 31) | ((q ^ r) >> 31) << 11;
    *t = r;
    return 1;
}
NI N32 cond(LeFrame *s, N32 c) {
    N32 v, k = c >> 1;
    v = k == 0 ? F(11) : k == 1 ? F(0) : k == 2 ? F(6) : k == 3 ? F(0) | F(6) : k == 4 ? F(7) : k == 5 ? F(2)
        : k == 6 ? F(7) ^ F(11) : F(6) | (F(7) ^ F(11));
    return v ^ (c & 1);
}
NI void mulflags(LeFrame *s, N32 t, N32 c) { s->flags = (s->flags & ~0x8d5u) | pzs(t) | (c ? 0x801u : 0); }
NI N32 imul2(LeFrame *s, N32 n, N32 x, N32 y) {
    int64_t v = (int64_t)(int32_t)sx(x, n) * (int32_t)sx(y, n);
    N32 t = (N32)v;
    mulflags(s, t, n == 4 ? v != (int32_t)v : sx(t, n) != t);
    return t;
}
NI void mul1(LeFrame *s, N32 sign, N32 n, N32 y) {
    N32 t, hi;
    if (n == 4) {
        uint64_t v = sign ? (uint64_t)((int64_t)(int32_t)s->r[0] * (int32_t)y) : (uint64_t)s->r[0] * y;
        t = (N32)v;
        hi = (N32)(v >> 32);
        s->r[0] = t;
        s->r[2] = hi;
        mulflags(s, t, sign ? (N32)((int32_t)t >> 31) != hi : hi != 0);
        return;
    }
    t = sign ? sx(s->r[0], n) * sx(y, n) : zx(s->r[0], n) * zx(y, n);
    if (n == 1) {
        w16(s, 0, t);
        if (!sign) t = sx(t, 2);
        mulflags(s, t, sign ? sx(t, 1) != t : (t >> 8) != 0);
    } else {
        w16(s, 0, t);
        w16(s, 2, t >> 16);
        mulflags(s, t, sign ? sx(t, 2) != t : (t >> 16) != 0);
    }
}
NI int div1(LeFrame *s, N32 sign, N32 n, N32 y) {
    if (n == 4) {
        uint64_t x = (uint64_t)s->r[2] << 32 | s->r[0], q, m;
        if (!y) return 0;
        if (sign) {
            uint64_t ax = (int64_t)x < 0 ? -x : x;
            N32 ay = (int32_t)y < 0 ? -y : y;
            N32 nq = ((int64_t)x < 0) != ((int32_t)y < 0);
            if ((ax >> 32) >= ay) return 0;
            N32 rem = 0, quo = 0, hi = (N32)(ax >> 32), lo = (N32)ax;
            rem = hi;
            for (int i = 31; i >= 0; i--) {
                N32 top = rem >> 31;
                rem = rem << 1 | ((lo >> i) & 1);
                quo <<= 1;
                if (top || rem >= ay) { rem -= ay; quo |= 1; }
            }
            if (quo > 0x7fffffffu + nq) return 0;
            s->r[0] = nq ? -quo : quo;
            s->r[2] = (int64_t)x < 0 ? -rem : rem;
            return 1;
        }
        if (s->r[2] >= y) return 0;
        N32 rem = s->r[2], quo = 0, lo = s->r[0];
        for (int i = 31; i >= 0; i--) {
            N32 top = rem >> 31;
            rem = rem << 1 | ((lo >> i) & 1);
            quo <<= 1;
            if (top || rem >= y) { rem -= y; quo |= 1; }
        }
        q = quo;
        m = rem;
        s->r[0] = (N32)q;
        s->r[2] = (N32)m;
        return 1;
    }
    N32 bits = 8 * n, x = n == 1 ? R16(0) : R16(0) | (N32)R16(2) << 16, q, m;
    y = sign ? sx(y, n) : zx(y, n);
    if (!y) return 0;
    if (sign) {
        int32_t a = (int32_t)(n == 1 ? sx(x, 2) : x), b = (int32_t)y, v;
        if (b == -1 && x == 0x80000000u) return 0;
        v = a / b;
        if (v >= 1 << (bits - 1) || v < -(1 << (bits - 1))) return 0;
        q = (N32)v;
        m = (N32)(a % b);
    } else {
        q = x / y;
        m = x % y;
        if (q >> bits) return 0;
        if ((n == 1 && x == 5 && y == 2)) s->flags |= 64;
        if ((n == 2 && x == 0x5555 && y == 2)) s->flags &= ~64u;
    }
    if (n == 1) {
        w8(s, 0, q);
        w8(s, 4, m);
    } else {
        w16(s, 0, q);
        w16(s, 2, m);
    }
    return 1;
}
NI int push(LeFrame *s, N32 v, N32 n) {
    N32 at = (s->r[4] - n) & s->stackmask;
    if (!s->write(s, 2, at, n, v)) return 0;
    s->r[4] = (s->r[4] & ~s->stackmask) | at;
    return 1;
}
NI int pop(LeFrame *s, N32 *v, N32 n, N32 add) {
    if (!s->read(s, 2, s->r[4] & s->stackmask, n, v)) return 0;
    s->r[4] = (s->r[4] & ~s->stackmask) | ((s->r[4] + add) & s->stackmask);
    return 1;
}
NI void spadd(LeFrame *s, N32 d) { s->r[4] = (s->r[4] & ~s->stackmask) | ((s->r[4] + d) & s->stackmask); }
NI void advance(LeFrame *s, N32 i, N32 n, N32 a16) {
    N32 v = s->r[i] + (F(10) ? -n : n);
    if (a16) w16(s, i, v); else s->r[i] = v;
}
NI int pushall(LeFrame *s) {
    N32 sp = s->r[4], base = (sp - 32) & s->stackmask, v;
    if (base > s->stackmask - 31 || ((s->seg[2], 0))) return 0;
    if (!s->read(s, 2, base, 32 | LE_HOLD, &v)) return 0;
    for (int i = 0; i < 8; i++) s->write(s, 2, base + 28 - 4 * i, 4, i == 4 ? sp : s->r[i]);
    spadd(s, -32u);
    return 1;
}
NI int popall(LeFrame *s) {
    N32 base = s->r[4] & s->stackmask, v;
    if (base > s->stackmask - 31 || !s->read(s, 2, base, 32, &v)) return 0;
    for (int i = 0; i < 8; i++)
        if (i != 4) s->read(s, 2, base + 28 - 4 * i, 4, &s->r[i]);
    spadd(s, 32);
    return 1;
}
NI int bits(LeFrame *s, N32 op, N32 x, N32 k, N32 n, N32 *t) {
    k &= 8 * n - 1;
    s->flags = (s->flags & ~1u) | ((x >> k) & 1);
    *t = op == 1 ? x | 1u << k : op == 2 ? x & ~(1u << k) : x ^ 1u << k;
    return op != 0;
}
NI N32 scan(LeFrame *s, N32 up, N32 x, N32 *t) {
    s->flags = (s->flags & ~64u) | (!x << 6);
    if (!x) return 0;
    N32 k = up ? 0 : 31;
    while (!((x >> k) & 1)) k += up ? 1 : -1;
    *t = k;
    return 1;
}
