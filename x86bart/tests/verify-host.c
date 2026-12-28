#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aot_gen.h"

static u8 memory[AOT_DIRECT_END + 0x10000 + 16];
static unsigned faults, guards, address, value;

void aot_st8(AotState *s, u32 addr, u32 v)
{
    faults++;
    address = addr;
    value = (u8)v;
    s->fault = 1;
}

void aot_st16(AotState *s, u32 addr, u32 v)
{
    fprintf(stderr, "IP=%x unexpected word store at %x value=%x\n", s->eip, addr, v);
    exit(1);
}

int aot_code_store(AotState *s, u32 addr, u32 bytes)
{
    guards++;
    address = addr;
    return addr >= s->code_lo && addr - s->code_lo < s->code_n && bytes == 1;
}

static unsigned flags_of_add(u8 a, u8 b)
{
    u8 sum = a + b;
    int n = (s8)a + (s8)b;
    return (a + b > 255) | (!__builtin_parity(sum) << 2) |
           (((a & 15) + (b & 15) > 15) << 4) | ((sum == 0) << 6) |
           (sum & 128) | ((n < -128 || n > 127) << 11);
}

enum inputs { ORIGINAL, CARRY, DIRTY_EFLAGS };

static bool check(u8 a, u8 b, unsigned exit, enum inputs inputs)
{
    bool fault = exit == AOT_FAULT, guard = exit == AOT_INTERP;
    unsigned ds = fault ? AOT_DIRECT_END : guard ? 0x20000 : 0x30000;
    unsigned pair = a * 256 + b;
    unsigned dx = inputs == ORIGINAL ? 0xabcd : 0xabcd ^ pair;
    unsigned di = inputs == ORIGINAL ? 0x100 : guard ? 0x100 + ((a ^ b) & 1) : (u16)(17 * pair + 0x101);
    AotState s = {
        .r = {0x1234ab00 | a, 1, 0x45670000 | dx, 0x87654300 | b, 4, 5, 6, 0x77770000 | di},
        .base = {[1] = 0x20000, [3] = ds}, .sel = {[1] = 0x2000, [3] = ds >> 4},
        .eip = 0x100, .cc_op = OP_EFLAGS, .steps = 3, .df = 1,
        .cc_src = inputs == CARRY ? CF_ : 0, .eflags = inputs == DIRTY_EFLAGS ? 3 : 2,
        .mem = memory, .code_lo = 0x20100, .code_n = 6,
    };
    u8 sum = a + b;
    unsigned flags = flags_of_add(a, b), ip = guard || fault ? 0x102 : dx;
    AotState expected = s;
    expected.r[0] = 0x1234ab00 | sum;
    unsigned slot = ds + di;
    u8 window[17];
    memset(window, 0x55, sizeof window);
    memcpy(memory + slot - 1, window, sizeof window);
    memory[slot] = (u8)~sum;
    window[1] = exit == AOT_LEAVE ? sum : (u8)~sum;
    faults = guards = 0;
    unsigned result = aot_f0(&s, 0);
    unsigned actual = aot_cc_all(s.cc_dst, s.cc_src, s.cc_src2, s.cc_op);
    if (result == exit && s.eip == ip && s.fault == fault && actual == flags &&
        !memcmp(s.r, expected.r, sizeof s.r) && !memcmp(s.base, expected.base, sizeof s.base) &&
        !memcmp(s.sel, expected.sel, sizeof s.sel) && s.df == expected.df && s.eflags == expected.eflags &&
        !memcmp(memory + slot - 1, window, sizeof window) &&
        faults == fault && guards == guard && (!(fault || guard) || address == slot) &&
        (!fault || value == sum)) return true;
    fprintf(stderr, "AL=%02x BL=%02x DI=%04x DX=%04x cc_src=%x eflags=%x exit=%u/%u IP=%x/%x flags=%x/%x EAX=%x/%x faults=%u guards=%u\n",
            a, b, di, dx, expected.cc_src, expected.eflags, result, exit, s.eip, ip, actual, flags,
            s.r[0], expected.r[0], faults, guards);
    for (unsigned i = 1; i < 8; i++)
        if (s.r[i] != expected.r[i])
            fprintf(stderr, "r[%u]=%08x/%08x\n", i, s.r[i], expected.r[i]);
    for (unsigned i = 0; i < 6; i++)
        if (s.sel[i] != expected.sel[i] || s.base[i] != expected.base[i])
            fprintf(stderr, "segment[%u]=%x:%x/%x:%x\n", i, s.sel[i], s.base[i], expected.sel[i], expected.base[i]);
    for (unsigned i = 0; i < sizeof window; i++)
        if (memory[slot - 1 + i] != window[i])
            fprintf(stderr, "memory[%x]=%02x/%02x\n", slot - 1 + i, memory[slot - 1 + i], window[i]);
    return false;
}

int main(void)
{
    for (enum inputs inputs = ORIGINAL; inputs <= CARRY; inputs++)
        for (unsigned a = 0; a < 256; a++)
            for (unsigned b = 0; b < 256; b++)
                if (!check(a, b, AOT_LEAVE, inputs) || !check(a, b, AOT_FAULT, inputs) ||
                    !check(a, b, AOT_INTERP, inputs)) return 1;
    if (!check(0, 0, AOT_LEAVE, DIRTY_EFLAGS)) return 1;
    puts("Host C passed 65536 ADD pairs x 2 carries x 3 exits and one dirty EFLAGS control");
}
