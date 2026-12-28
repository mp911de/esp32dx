#ifdef __riscv

enum { RAM, VETO, READ_FAULT, WRITE_FAULT };
enum { NO_CALL = RAM, WRONG_CALL = 99 };

static u32 mode_of(const AotState *s)
{
    return (u32)s->cpu;
}

static int veto(AotState *s, u32 address, u32 size)
{
    s->extra = address == 0x240 && size == 2 && s->extra == NO_CALL ? VETO : WRONG_CALL;
    return 1;
}

static u32 unexpected_read(AotState *s, u32 address)
{
    s->extra = WRONG_CALL;
    return 0xffff;
}

static u32 read_for_write(AotState *s, u32 address)
{
    s->extra = address == 0xc0240 && s->extra == NO_CALL ? READ_FAULT : WRONG_CALL;
    s->fault = mode_of(s) == READ_FAULT;
    return 0xffff;
}

static void denied_store(AotState *s, u32 address, u32 value)
{
    s->extra = address == 0xc0240 && !(u16)value && s->extra == READ_FAULT ? WRITE_FAULT : WRONG_CALL;
    s->fault = 1;
}

__attribute__((retain)) const void *const endpoints[16] = {
    [0] = veto, [3] = unexpected_read, [6] = read_for_write, [9] = denied_store
};

#define CHECK(test) do { if (!(test)) return #test; } while (0)

__attribute__((retain)) const char *verify(AotState *s, u32 mode)
{
    const u32 *header = (const u32 *)0x4a000000;
    const AotEntry *hash = (const AotEntry *)header[9];
    AotFn *const *fn = (AotFn *const *)header[10];
    u32 key = 0x20000100;
    u32 pos = (key * 0x9e3779b1u) >> header[7];
    while (hash[pos].key && hash[pos].key != key) pos = (pos + 1) & (header[6] - 1);
    AotEntry start = hash[pos];
    CHECK(start.key == key && start.fn < header[5]);
    s->cpu = (void *)mode;
    s->mem = (u8 *)(s + 1);
    s->r[0] = 0xabcd0000;
    s->r[7] = 0x76543210;
    s->eip = 0x100;
    s->base[1] = 0x20000;
    s->base[3] = mode >= READ_FAULT ? 0xc0000 : 0;
    s->cc_op = OP_EFLAGS;
    s->cc_src = CF_;
    s->steps = 10;
    s->code_lo = 0x241;
    s->code_n = mode == VETO;
    u16 *word = (u16 *)(s->mem + 0x240);
    *word = 0xffff;
    u32 exit = fn[start.fn](s, start.label);
    CHECK(s->r[0] == 0xabcd1234);
    CHECK(s->steps == 4);
    CHECK(s->extra == mode);
    CHECK(s->fault == (mode >= READ_FAULT));
    if (mode != RAM) {
        CHECK(exit == (mode == VETO ? AOT_INTERP : AOT_FAULT));
        CHECK(s->eip == 0x103 && *word == 0xffff);
        CHECK(s->cc_op == OP_EFLAGS && s->cc_src == CF_);
        return 0;
    }
    CHECK(exit == AOT_CHAIN && s->eip == 0x115 && *word == 0);
    CHECK(aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) == 0x55);
    CHECK(s->next >> 16 < header[5]);
    exit = fn[s->next >> 16](s, (u16)s->next);
    CHECK(exit == AOT_LEAVE && s->eip == 0x4466);
    CHECK(s->r[0] == 0xabcd1235 && s->r[7] == 0x76543210 && s->steps == 2);
    return 0;
}
#else
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
typedef uint8_t u8;
#include "rv32.h"

int main(int argc, char **argv)
{
    u8 payload[65536];
    size_t size = fread(payload, 1, sizeof payload, stdin);
    if (argc != 2 || !feof(stdin) || ferror(stdin)) return 2;
    const char *names[] = {"RAM chain", "code veto", "read-for-write fault", "store fault"};
    for (unsigned i = 0; i < 4; i++) {
        u8 ram[4096] = {0};
        u32 regs[32] = {[1] = 0xdead0000, [2] = 0x30000000 + sizeof ram, [10] = 0x30000000, [11] = i};
        if (!bart_rv_call(payload, size, strtoul(argv[1], NULL, 10), regs, ram, sizeof ram)) {
            fprintf(stderr, "%s RV32I execution failed\n", names[i]);
            return 2;
        }
        if (regs[10]) {
            u32 pos = regs[10] - 0x4a000000;
            if (pos >= size) return 2;
            fprintf(stderr, "%s failed %.*s\n", names[i], (int)(size - pos), payload + pos);
            return 1;
        }
    }
    printf("Linked RV32I RAM chain, code veto, read-for-write and store faults passed\n");
    return 0;
}
#endif
