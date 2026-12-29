#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "aot_gen.h"

static unsigned long long retired;
#include "counted.h"

static int compact(const u8 *code, size_t size)
{
    u32 ram[8] = {0x12345678, 0x9abcdef1};
    u32 regs[32] = {[1] = RV_END, [10] = RV_RAM};
    const bool ended = bart_rv_call(code, size, RV_SLOT, regs, (u8 *)ram, sizeof ram);
    if (ended && !regs[10]) return printf("Compact instructions agree with their wide forms\n") < 0;
    fprintf(stderr, "check %u failed, ended=%d\n", regs[10], ended);
    return 1;
}

int main(int argc, char **argv)
{
    (void)argv;
    const size_t state_size = offsetof(AotState, rs) + sizeof(u32);
    u8 code[8192];
    size_t size = fread(code, 1, sizeof code, stdin);
    if (argc > 1 && size && feof(stdin)) return compact(code, size);
    if (!size || size % 4 || !feof(stdin) || ferror(stdin)) return 2;
    const unsigned vectors = 2 * 65536;
    for (u32 vector = 0; vector < vectors; vector++) {
        u16 i = vector;
        AotState expected = {
            .r = {0xabcd0000 | i, 0x12340000 | (i ^ 0x55), 0x56780000 | i,
                  0x43210000 | i, 0x1000, 0x8888, 0x7777, 0x9999},
            .eip = 0x100, .steps = 10, .df = 1, .cc_op = OP_EFLAGS,
            .cc_src = i & 0x8d5, .eflags = 2, .sel = {[1] = 0x2000},
            .base = {[1] = 0x20000}
        };
        bool varied = vector >= 65536;
        if (varied) {
            expected.r[2] ^= 0xabcd;
            expected.r[3] = 0x43210000 | (u16)(17 * i + 1);
            expected.r[6] = 0xa5a57777 ^ i;
        }
        u8 ram[1024] = {0};
        memcpy(ram, &expected, state_size);
        AotState host = expected;
        u32 exit = aot_f0(&host, 0);
        u32 regs[32] = {[1] = 0xdead0000, [2] = 0x30000000 + sizeof ram, [10] = 0x30000000};
        if (varied)
            for (unsigned j = 3; j < 32; j++)
                if (j != 10 && j != 11) regs[j] = 0xdead0000 | (j << 8) | (i & 255);
        if (!bart_rv_call(code, size, 0x4a000000, regs, ram, sizeof ram) || regs[10] != AOT_LEAVE) {
            fprintf(stderr, "RV32I execution or exit failed at input=%04x a0=%08x\n", vector, regs[10]);
            return 2;
        }
        expected.r[0] = (expected.r[0] & ~0xff00u) | ((expected.r[1] & 255) << 8);
        expected.r[1] = (expected.r[1] & ~65535u) | ((expected.r[3] + expected.r[6] + 37) & 65535);
        expected.eip = expected.r[2] & 65535;
        expected.steps -= 3;
        if (exit != AOT_LEAVE || memcmp(&host, &expected, state_size)) {
            fprintf(stderr, "Host state or exit differs at input=%04x exit=%u\n", vector, exit);
            return 1;
        }
        for (unsigned j = 0; j < state_size + 64; j += 4) {
            u32 actual = le_word(ram + j), want = j < state_size ? le_word((u8 *)&expected + j) : 0;
            if (actual != want) {
                fprintf(stderr, "input=%04x state+%u expected=%08x actual=%08x\n", vector, j, want, actual);
                return 1;
            }
        }
    }
    printf("RV32I vectors=%u x86=%u retired=%llu text=%zu bytes static=%zu\n",
           vectors, vectors * 3, retired, size, size / 4);
    return 0;
}
