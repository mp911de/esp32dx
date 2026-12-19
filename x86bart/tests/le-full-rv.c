#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "le-frame.h"
enum { SLOT = 0x4a000000, RAM = 0x30000000, CODE = 0x20000000, SIZE = 65536, STOP = 0xdead0000u, READ = 0xdead0004u, WRITE = 0xdead0008u };
typedef struct { N32 kind, seg, ea, n, v; } Access;
typedef struct { Access at[64]; unsigned count; N32 seed; } Log;
static uint8_t *payload, ram[SIZE], window[32];
static N32 payload_size, x[32];
static Log host_log, rv_log;

static N32 mix(N32 v) { v ^= v >> 16; v *= 0x45d9f3bu; v ^= v >> 15; v *= 0x2c1b3c6du; return v ^ v >> 13; }
static N32 value(const Log *l, N32 seg, N32 ea, N32 n)
{
    N32 v = mix(ea * 31 + seg + l->seed), w = n & 255;
    if (!(v & 0x700)) v = v & 1 ? 0xffffffffu : v & 2 ? 0x80008080u : 0;
    return w == 1 ? v & 255 : w == 2 ? v & 65535 : v;
}
static int access(Log *l, N32 kind, N32 seg, N32 ea, N32 n, N32 *v)
{
    if (l->count == 64) exit(3);
    if (kind == 0) *v = value(l, seg, ea, n);
    N32 w = n & 255, seen = kind ? (w == 1 ? *v & 255 : w == 2 ? *v & 65535 : *v) : 0;
    l->at[l->count++] = (Access){kind, seg, ea, n, seen};
    return mix(l->seed + l->count) % 23 != 0;
}
static int host_read(LeFrame *f, N32 s, N32 a, N32 n, N32 *v) { (void)f; return access(&host_log, 0, s, a, n, v); }
static int host_write(LeFrame *f, N32 s, N32 a, N32 n, N32 v) { (void)f; return access(&host_log, 1, s, a, n, &v); }

static uint8_t *map(N32 a, N32 n, int write)
{
    if (a - RAM <= SIZE - n) return ram + (a - RAM);
    if (!write && a - SLOT <= payload_size - n) return payload + (a - SLOT);
    if (!write && a - CODE <= sizeof(window) - n) return window + (a - CODE);
    return NULL;
}
static N32 sg(N32 v, unsigned b) { N32 s = 1u << (b - 1); return ((v & (2 * s - 1)) ^ s) - s; }
#define BAD(why) do { fprintf(stderr, "rv32 %s pc=%x v=%x\n", why, pc, v); return 0; } while (0)
static int load(N32 a, N32 fn, N32 *out)
{
    N32 n = 1u << (fn & 3), t = 0;
    uint8_t *p = fn == 3 || fn > 5 || a & (n - 1) ? NULL : map(a, n, 0);
    if (!p) return 0;
    memcpy(&t, p, n);
    *out = fn < 2 ? sg(t, 8 * n) : t;
    return 1;
}
static int store(N32 a, N32 n, N32 t)
{
    uint8_t *p = a & (n - 1) ? NULL : map(a, n, 1);
    if (p) memcpy(p, &t, n);
    return p != NULL;
}
static int run(N32 pc)
{
    for (unsigned budget = 0; budget < 200000; budget++) {
        x[0] = 0;
        N32 v = 0;
        if (pc == STOP) return 1;
        if (pc == READ) {
            N32 t;
            int ok = access(&rv_log, 0, x[11], x[12], x[13], &t);
            if (!store(x[14], 4, t)) BAD("callback");
            x[10] = ok;
            pc = x[1];
            continue;
        }
        if (pc == WRITE) {
            x[10] = access(&rv_log, 1, x[11], x[12], x[13], &x[14]);
            pc = x[1];
            continue;
        }
        if (pc - SLOT > payload_size - 2 || pc & 1) BAD("fetch");
        memcpy(&v, payload + pc - SLOT, pc - SLOT <= payload_size - 4 ? 4 : 2);
        if ((v & 3) != 3) {
            v &= 0xffff;
            N32 fn = v >> 13, rd = v >> 7 & 31, r2 = v >> 2 & 31, p1 = 8 + (v >> 7 & 7), p2 = 8 + (v >> 2 & 7);
            N32 imm = sg((v >> 7 & 32) | (v >> 2 & 31), 6), next = pc + 2;
            N32 lw = (v >> 7 & 0x38) | (v >> 4 & 4) | (v << 1 & 0x40);
            N32 jmp = sg((v >> 1 & 0x800) | (v << 2 & 0x400) | (v >> 1 & 0x300) | (v << 1 & 0x80) | (v >> 1 & 0x40) | (v << 3 & 0x20) | (v >> 7 & 0x10) | (v >> 2 & 0xe), 12);
            switch ((v & 3) << 3 | fn) {
            case 0: {
                N32 u = (v >> 7 & 0x30) | (v >> 1 & 0x3c0) | (v >> 4 & 4) | (v >> 2 & 8);
                if (!u) BAD("illegal");
                x[p2] = x[2] + u;
                break;
            }
            case 2: if (!load(x[p1] + lw, 2, &x[p2])) BAD("c.lw"); break;
            case 6: if (!store(x[p1] + lw, 4, x[p2])) BAD("c.sw"); break;
            case 8: x[rd] += imm; break;
            case 9: x[1] = next; next = pc + jmp; break;
            case 10: x[rd] = imm; break;
            case 11:
                if (rd == 2) x[2] += sg((v >> 3 & 0x200) | (v >> 2 & 0x10) | (v << 1 & 0x40) | (v << 4 & 0x180) | (v << 3 & 0x20), 10);
                else x[rd] = imm << 12;
                break;
            case 12:
                switch (v >> 10 & 3) {
                case 0: x[p1] >>= imm & 31; break;
                case 1: x[p1] = (N32)((int32_t)x[p1] >> (imm & 31)); break;
                case 2: x[p1] &= imm; break;
                case 3:
                    if (v & 0x1000) BAD("c.arith");
                    switch (v >> 5 & 3) {
                    case 0: x[p1] -= x[p2]; break;
                    case 1: x[p1] ^= x[p2]; break;
                    case 2: x[p1] |= x[p2]; break;
                    case 3: x[p1] &= x[p2]; break;
                    }
                }
                break;
            case 13: next = pc + jmp; break;
            case 14: case 15:
                if ((x[p1] == 0) == (fn == 6))
                    next = pc + sg((v >> 4 & 0x100) | (v << 1 & 0xc0) | (v << 3 & 0x20) | (v >> 7 & 0x18) | (v >> 2 & 6), 9);
                break;
            case 16: x[rd] <<= imm & 31; break;
            case 18: if (!load(x[2] + ((v >> 7 & 32) | (v >> 2 & 0x1c) | (v << 4 & 0xc0)), 2, &x[rd])) BAD("c.lwsp"); break;
            case 20:
                if (!r2) {
                    N32 to = x[rd];
                    if (!rd) BAD("ebreak");
                    if (v & 0x1000) x[1] = next;
                    next = to & ~1u;
                } else x[rd] = x[r2] + (v & 0x1000 ? x[rd] : 0);
                break;
            case 22: if (!store(x[2] + ((v >> 7 & 0x3c) | (v >> 1 & 0xc0)), 4, x[r2])) BAD("c.swsp"); break;
            default: BAD("compressed");
            }
            pc = next;
            continue;
        }
        N32 rd = v >> 7 & 31, fn = v >> 12 & 7, hi = v >> 25, a = x[v >> 15 & 31], b = x[v >> 20 & 31], next = pc + 4, imm = sg(v >> 20, 12), to = 0;
        switch (v & 127) {
        case 0x37: x[rd] = v & 0xfffff000u; break;
        case 0x17: x[rd] = pc + (v & 0xfffff000u); break;
        case 0x6f:
            x[rd] = next;
            next = pc + sg((v >> 11 & 0x100000) | (v & 0xff000) | (v >> 9 & 0x800) | (v >> 20 & 0x7fe), 21);
            break;
        case 0x67: x[rd] = next; next = (a + imm) & ~1u; break;
        case 0x63: {
            int take = fn < 2 ? a == b : fn < 4 ? -1 : fn < 6 ? (int32_t)a < (int32_t)b : a < b;
            if (take < 0) BAD("branch");
            if (take ^ (int)(fn & 1)) next = pc + sg((v >> 19 & 0x1000) | (v << 4 & 0x800) | (v >> 20 & 0x7e0) | (v >> 7 & 0x1e), 13);
            break;
        }
        case 3: if (!load(a + imm, fn, &to)) BAD("load"); x[rd] = to; break;
        case 0x23: if (fn > 2 || !store(a + sg(hi << 5 | rd, 12), 1u << fn, b)) BAD("store"); break;
        case 0x33:
            if (hi == 1) {
                int64_t sa = (int32_t)a, sb = (int32_t)b;
                switch (fn) {
                case 0: to = a * b; break;
                case 1: to = (N32)(sa * sb >> 32); break;
                case 2: to = (N32)(sa * (int64_t)(uint64_t)b >> 32); break;
                case 3: to = (N32)((uint64_t)a * b >> 32); break;
                case 4: to = !b ? ~0u : (N32)(sa / sb); break;
                case 5: to = !b ? ~0u : a / b; break;
                case 6: to = !b ? a : (N32)(sa % sb); break;
                case 7: to = !b ? a : a % b; break;
                }
                x[rd] = to;
                break;
            }
        case 0x13: {
            int reg = (v & 127) == 0x33;
            N32 c = reg ? b : imm;
            if ((reg || fn == 1 || fn == 5) && hi && !(hi == 32 && (fn == 5 || (reg && !fn)))) BAD("arith");
            switch (fn) {
            case 0: to = reg && hi ? a - c : a + c; break;
            case 1: to = a << (c & 31); break;
            case 2: to = (int32_t)a < (int32_t)c; break;
            case 3: to = a < c; break;
            case 4: to = a ^ c; break;
            case 5: to = hi == 32 ? (N32)((int32_t)a >> (c & 31)) : a >> (c & 31); break;
            case 6: to = a | c; break;
            case 7: to = a & c; break;
            }
            x[rd] = to;
            break;
        }
        default: BAD("opcode");
        }
        pc = next;
    }
    fprintf(stderr, "rv32 budget\n");
    return 0;
}

int main(int argc, char **argv)
{
    FILE *f = argc == 4 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    payload_size = (N32)ftell(f) - 80;
    payload = malloc(payload_size);
    fseek(f, 80, SEEK_SET);
    if (fread(payload, 1, payload_size, f) != payload_size) return 2;
    fclose(f);
    void *lib = dlopen(argv[2], RTLD_NOW);
    int (*native)(LeFrame *, const uint8_t *, N32) = lib ? (int (*)(LeFrame *, const uint8_t *, N32))dlsym(lib, "le_native") : NULL;
    if (!native) return 2;
    N32 h[16], rounds = (N32)atoi(argv[3]), sites = 0, trials = 0, done = 0;
    memcpy(h, payload, 64);
    const uint8_t *image = payload + (h[14] - SLOT);
    for (N32 at = 0; at < h[4]; at++) {
        int owned = 0;
        for (N32 round = 0; round < rounds; round++) {
            N32 seed = mix(at * 64 + round + 1), w[24] = {0};
            LeFrame g = {0};
            for (unsigned i = 0; i < 16; i++) {
                window[i] = at + i < h[4] ? image[at + i] : 0;
            }
            for (unsigned i = 0; i < 8; i++) {
                N32 q = mix(seed + i);
                g.r[i] = q & 0x300 ? q : q & 1 ? 0xffffffffu : q & 2 ? 0x80000000u : q & 31;
            }
            if (round & 1) g.r[2] = (N32)((int32_t)g.r[0] >> 31);
            for (unsigned i = 0; i < 6; i++) g.seg[i] = mix(seed + 8 + i) & 0xffff;
            g.ip = 0x80000000u + at;
            g.flags = (mix(seed + 20) & 0x3ed5u) | 2;
            g.stackmask = round % 5 == 4 ? 0xffff : 0xffffffffu;
            g.flagmask = 0x277fd7u;
            memcpy(w, &g, 18 * 4);
            w[22] = READ;
            w[23] = WRITE;
            memcpy(ram, w, sizeof w);
            host_log = rv_log = (Log){.seed = seed};
            g.read = host_read;
            g.write = host_write;
            int rc = native(&g, window, at);
            memset(x, 0, sizeof x);
            x[1] = STOP;
            x[2] = RAM + SIZE - 64;
            x[10] = RAM;
            x[11] = CODE;
            x[12] = at;
            if (!run(h[6])) { printf("stopped offset=%x round=%u\n", at, round); return 1; }
            N32 expect[24];
            memcpy(expect, w, sizeof w);
            memcpy(expect, &g, 21 * 4);
            int same = x[10] == (N32)rc && rv_log.count == host_log.count && !memcmp(rv_log.at, host_log.at, host_log.count * sizeof(Access)) && (!rc || !memcmp(expect, ram, 21 * 4));
            if (!same) {
                printf("mismatch offset=%x round=%u rc=%d/%d accesses=%u/%u\n", at, round, rc, (int)x[10], host_log.count, rv_log.count);
                return 1;
            }
            trials++;
            done += rc != 0;
            owned |= rc != 0;
        }
        sites += (N32)owned;
    }
    printf("sites=%u trials=%u completed=%u bytes=%u\n", sites, trials, done, h[4]);
    return !done;
}
