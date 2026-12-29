#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aot_gen.h"

enum { RAM = 0xa0000 };
static u8 memory[RAM + 0x10000 + 16];
static unsigned writes, address, value;

u32 aot_write8(AotState *s, u32 addr, u32 v)
{
    writes++;
    address = addr;
    value = (u8)v;
    return AOT_INTERP;
}

static unsigned flags_of_add(u8 a, u8 b)
{
    u8 sum = a + b;
    int n = (s8)a + (s8)b;
    return (a + b > 255) | (!__builtin_parity(sum) << 2) |
           (((a & 15) + (b & 15) > 15) << 4) | ((sum == 0) << 6) |
           (sum & 128) | ((n < -128 || n > 127) << 11);
}

enum place { DIRECT, ABOVE_RAM, CODE };
enum inputs { ORIGINAL, CARRY, DIRTY_EFLAGS };

static bool check(u8 a, u8 b, enum place place, enum inputs inputs)
{
    bool guard = place == CODE, refused = place != DIRECT;
    unsigned exit = refused ? AOT_INTERP : AOT_LEAVE;
    unsigned ds = place == ABOVE_RAM ? RAM : guard ? 0x20000 : 0x30000;
    unsigned pair = a * 256 + b;
    unsigned dx = inputs == ORIGINAL ? 0xabcd : 0xabcd ^ pair;
    unsigned di = inputs == ORIGINAL ? 0x100 : guard ? 0x100 + ((a ^ b) & 1) : (u16)(17 * pair + 0x101);
    AotState s = {
        .r = {0x1234ab00 | a, 1, 0x45670000 | dx, 0x87654300 | b, 4, 5, 6, 0x77770000 | di},
        .base = {[1] = 0x20000, [3] = ds}, .sel = {[1] = 0x2000, [3] = ds >> 4},
        .eip = 0x100, .cc_op = OP_EFLAGS, .steps = 3, .df = 1,
        .cc_src = inputs == CARRY ? CF_ : 0, .eflags = inputs == DIRTY_EFLAGS ? 3 : 2,
        .mem = memory, .ram_end = RAM - 3, .store_from = 0x20106,
    };
    u8 sum = a + b;
    unsigned flags = flags_of_add(a, b), ip = refused ? 0x102 : dx;
    AotState expected = s;
    expected.r[0] = 0x1234ab00 | sum;
    unsigned slot = ds + di;
    u8 window[17];
    memset(window, 0x55, sizeof window);
    memcpy(memory + slot - 1, window, sizeof window);
    memory[slot] = (u8)~sum;
    window[1] = exit == AOT_LEAVE ? sum : (u8)~sum;
    writes = 0;
    unsigned result = aot_f0(&s, 0);
    unsigned actual = aot_cc_all(s.cc_dst, s.cc_src, s.cc_src2, s.cc_op);
    if (result == exit && s.eip == ip && actual == flags &&
        !memcmp(s.r, expected.r, sizeof s.r) && !memcmp(s.base, expected.base, sizeof s.base) &&
        !memcmp(s.sel, expected.sel, sizeof s.sel) && s.df == expected.df && s.eflags == expected.eflags &&
        !memcmp(memory + slot - 1, window, sizeof window) &&
        writes == refused && (!refused || (address == slot && value == sum))) return true;
    fprintf(stderr, "AL=%02x BL=%02x DI=%04x DX=%04x cc_src=%x eflags=%x exit=%u/%u IP=%x/%x flags=%x/%x EAX=%x/%x writes=%u\n",
            a, b, di, dx, expected.cc_src, expected.eflags, result, exit, s.eip, ip, actual, flags,
            s.r[0], expected.r[0], writes);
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
                if (!check(a, b, DIRECT, inputs) || !check(a, b, ABOVE_RAM, inputs) ||
                    !check(a, b, CODE, inputs)) return 1;
    if (!check(0, 0, DIRECT, DIRTY_EFLAGS)) return 1;
    puts("Host C passed 65536 ADD pairs x 2 carries x 3 places and one dirty EFLAGS control");
}
