#include <stdio.h>
#include <stdlib.h>
#include "aot_gen.h"

static u8 memory[0x110000];
static unsigned calls, address, value;

u32 aot_write8(AotState *s, u32 addr, u32 v)
{
    calls++;
    address = addr;
    value = (u8)v;
    return AOT_CONTINUE;
}

u64 aot_read8(AotState *s, u32 addr) { return AOT_RESULT(0, AOT_INTERP); }
u64 aot_read16(AotState *s, u32 addr) { return AOT_RESULT(0, AOT_INTERP); }
u32 aot_write16(AotState *s, u32 addr, u32 v) { return AOT_INTERP; }

#if defined(CASE_REP) || defined(CASE_MOVSW) || defined(CASE_MOVSD)
static unsigned completed, fault_after;
static enum { GUARD_ONLY, COPY_INTERRUPTED, COPY_RESUMED } phase;
static u32 refused_op, seen_op;

u32 aot_repeat(AotState *s, u32 op)
{
    if (phase == GUARD_ONLY) {
        seen_op = op;
        return AOT_INTERP;
    }
    int step = s->df * (int)completed;
    if (op != AOT_REPEAT(0xa4, 1, 3, 1) || lo16(s->r[1]) != 4 - completed || s->base[3] != 0x10000 || s->base[0] != 0x30000 ||
        lo16(s->r[6]) != (u16)(0xfffc + step) || lo16(s->r[7]) != (u16)step) {
        fprintf(stderr, "MOVSB after %u transfers op=%x base=%x:%x SI=%x DI=%x CX=%x\n",
                completed, op, s->base[3], s->base[0], s->r[6], s->r[7], s->r[1]);
        exit(1);
    }
    u32 now = fault_after - completed;
    completed = fault_after;
    s->r[1] -= now;
    s->r[6] = (s->r[6] & ~65535u) | lo16(s->r[6] + s->df * now);
    s->r[7] = (s->r[7] & ~65535u) | lo16(s->r[7] + s->df * now);
    s->steps -= fault_after == 4;
    return fault_after < 4 ? AOT_INTERP : AOT_CONTINUE;
}
#endif

int main(void)
{
    AotState s = {.r = {7, 0, 0x1234, 2, 0x200}, .eip = 0x100, .steps = 100,
                  .df = 1, .ram_end = 0x9fffd, .mem = memory};
#if defined(CASE_WRAP)
    s.eip = 0;
    s.base[1] = 0xf0000;
    s.sel[1] = 0xf000;
    memory[0x1fe] = 0xff;
    unsigned exit = aot_f0(&s, 0);
    unsigned word = memory[0x1fe] | (memory[0x1ff] << 8);
    if (exit == AOT_CHAIN && s.eip == 4 && s.r[0] == 0x2000 && s.r[4] == 0x1fe && word == 0x2000) return 0;
    fprintf(stderr, "PUSH relocated 3000 at f000 exit=%u IP=%x/4 AX=%x/2000 SP=%x/1fe word=%x/2000\n",
            exit, s.eip, s.r[0], s.r[4], word);
#elif defined(CASE_ES)
    memory[0x10] = 0x41;
    unsigned exit = aot_f0(&s, 0);
    if (exit == AOT_LEAVE && calls == 1 && address == 0xb8010 && value == 0x41 &&
        memory[0xb8010] == 0 && s.sel[0] == 0xb800) return 0;
    fprintf(stderr, "ES reload expected one b8010=41 MMIO store, no RAM write. "
            "exit=%u ES=%x calls=%u addr=%x value=%x RAM=%x\n",
            exit, s.sel[0], calls, address, value, memory[0xb8010]);
#elif defined(CASE_PATCH)
    static const struct { u8 jump; unsigned ip; } cases[] = {{0x7d, 0x10a}, {0x7e, 0x104}, {0x74, 0x102}};
    memory[0x103] = 6;
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        AotState t = s;
        memory[0x102] = cases[i].jump;
        aot_f0(&t, 0);
        if (t.eip == cases[i].ip) continue;
        fprintf(stderr, "Jump patched to %x IP=%x/%x\n", cases[i].jump, t.eip, cases[i].ip);
        return 1;
    }
    return 0;
#elif defined(CASE_SAR)
    s.r[0] = 0x80000000;
    unsigned exit = aot_f0(&s, 0);
    if (exit == AOT_LEAVE && s.r[0] == 0xc0000000 && s.eip == 0x1234) return 0;
    fprintf(stderr, "SAR 80000000,1 EAX=%x/c0000000 IP=%x/1234 exit=%u/%u\n",
            s.r[0], s.eip, exit, AOT_LEAVE);
#elif defined(CASE_SUB)
    static const struct { u32 eax, ebx, result, flags; } cases[] = {
        {7, 2, 5, 4}, {0xabcd0002, 0xbeef0007, 0xabcdfffb, 0x91}, {0, 0, 0, 0x44},
        {0x8000, 1, 0x7fff, 0x814}, {0x7fff, 0xffff, 0x8000, 0x885}, {0x100, 1, 0xff, 0x14}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        AotState t = s;
        t.r[0] = cases[i].eax;
        t.r[3] = cases[i].ebx;
        unsigned exit = aot_f0(&t, 0);
        unsigned flags = aot_cc_all(t.cc_dst, t.cc_src, t.cc_src2, t.cc_op);
        unsigned carry = aot_cc_c(t.cc_dst, t.cc_src, t.cc_src2, t.cc_op);
        if (exit != AOT_LEAVE || t.eip != 0x1234 || t.r[0] != cases[i].result ||
            flags != cases[i].flags || carry != (cases[i].flags & 1)) {
            fprintf(stderr, "SUB %x,%x EAX=%x/%x IP=%x/1234 exit=%u flags=%x/%x carry=%u/%u\n",
                    cases[i].eax, cases[i].ebx, t.r[0], cases[i].result, t.eip, exit,
                    flags, cases[i].flags, carry, cases[i].flags & 1);
            return 1;
        }
    }
    return 0;
#elif defined(CASE_REP) || defined(CASE_MOVSW) || defined(CASE_MOVSD)
    s.base[0] = 0x30000;
#if defined(CASE_REP)
    refused_op = AOT_REPEAT(0xa4, 1, 3, 1);
#elif defined(CASE_MOVSW)
    refused_op = AOT_REPEAT(0xa4, 2, 3, 1);
#else
    refused_op = AOT_REPEAT(0xa4, 4, 3, 1);
#endif
    s.r[1] = 4;
    s.r[7] = 0xfffe;
    AotState guarded = s;
    unsigned status = aot_f0(&guarded, 0);
    if (status != AOT_INTERP || seen_op != refused_op || guarded.eip != s.eip || guarded.r[1] != s.r[1] ||
        guarded.r[6] != s.r[6] || guarded.r[7] != s.r[7]) {
        fprintf(stderr, "REP refused op=%x/%x exit=%u IP=%x CX=%x SI=%x DI=%x\n",
                seen_op, refused_op, status, guarded.eip, guarded.r[1], guarded.r[6], guarded.r[7]);
        return 1;
    }
#if defined(CASE_REP)
    s.r[1] = 0x12340004;
    s.r[6] = 0x4321fffc;
    s.r[7] = 0x67890000;
    s.base[3] = 0x10000;
    s.cc_op = OP_EFLAGS;
    s.cc_src = 0x45;
    for (int df = 1; df >= -1; df -= 2) {
        for (unsigned partial = 0; partial < 4; partial++) {
            AotState t = s;
            t.df = df;
            completed = 0;
            for (phase = COPY_INTERRUPTED; phase <= COPY_RESUMED; phase++) {
                unsigned moved = phase == COPY_RESUMED ? 4 : partial;
                fault_after = moved;
                unsigned exit = aot_f0(&t, 0);
                int step = df * (int)moved;
                u32 si = 0x43210000u | (u16)(0xfffc + step), di = 0x67890000u | (u16)step;
                if (exit != (phase == COPY_RESUMED ? AOT_CHAIN : AOT_INTERP) ||
                    t.eip != (phase == COPY_RESUMED ? 0x102 : 0x100) || t.r[1] != s.r[1] - moved ||
                    t.r[6] != si || t.r[7] != di || completed != moved ||
                    t.df != df || t.steps != s.steps - (phase == COPY_RESUMED) || t.cc_op != s.cc_op || t.cc_src != s.cc_src) {
                    fprintf(stderr, "MOVSB DF=%d partial=%u resume=%d exit=%u IP=%x CX=%x/%x SI=%x/%x DI=%x/%x\n",
                            df, partial, phase == COPY_RESUMED, exit, t.eip, t.r[1], s.r[1] - moved, t.r[6], si, t.r[7], di);
                    return 1;
                }
            }
        }
    }
#endif
    return 0;
#endif
    return 1;
}
