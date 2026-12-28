#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aot_gen.h"

#define RAM 0x20000u
#define CODE 0x10000u
#define SLOT 0x12ffeu
#define SEG_CS 1
#define SEG_SS 2
#define CPU_RUNNING 0
#define MAX_FUNCTIONS 1

typedef u32 uword;
typedef struct { uword addr1; } OptAddr;
typedef struct {
    union { u32 r32; u16 r16; u8 r8[2]; } gprx[8];
    struct { u32 sel, base; } seg[6];
    u32 next_ip, ip, flags, cr0, cr2, sp_mask;
    int excno, excerr, stop;
    bool code16;
    long cycle;
    struct { u32 mask; } cc;
    struct { u32 paddr; } ifetch;
    u8 *phys_mem;
    u32 phys_mem_size;
} CPUI386;

static CPUI386 machine;
static AotState aot_s;
static enum { BART_NONE } bart_stage;
static u32 insns_interp;
static unsigned long long aot_map_checks, aot_map_bad, aot_smc_exits;
void (*aot_wrote)(uword, unsigned);
static unsigned slow;
static enum { SHARED, BOUNDARY, FAULT, FAULT_SELECTOR, FAULT_BASE, SAVED, REWRITE, REWRITE_WRONG, SCENARIOS } scenario;
static const char *const scenario_names[SCENARIOS] = {
    "shared", "boundary", "fault", "fault-selector", "fault-base", "saved", "rewrite", "rewrite-wrong",
};

static bool faulting(void)
{
    return scenario == FAULT || scenario == FAULT_SELECTOR || scenario == FAULT_BASE;
}

static bool translate8r(CPUI386 *cpu, OptAddr *res, int seg, uword addr)
{
    res->addr1 = cpu->seg[seg].base + addr;
    return true;
}
static void tlb_clear(CPUI386 *cpu) { (void)cpu; }
static void refresh_flags(CPUI386 *cpu) { (void)cpu; }
static void write16(CPUI386 *cpu, u32 at, u16 value)
{
    if (aot_wrote) aot_wrote(at, 2);
    cpu->phys_mem[at] = value;
    cpu->phys_mem[at + 1] = value >> 8;
}

static bool cpu_exec1(CPUI386 *cpu, int count, long deadline)
{
    (void)count, (void)deadline;
    const u8 *code = cpu->phys_mem + CODE + cpu->next_ip;
    cpu->ip = cpu->next_ip;
    insns_interp++;
    if (code[0] == 0xf7) {
        cpu->excno = 0;
        cpu->excerr = 0;
        return false;
    }
    if (code[0] == 0x31) cpu->next_ip += 2;
    else if (code[0] == 0x9c) {
        cpu->gprx[4].r32 -= 2;
        write16(cpu, SLOT, 0x0246);
        cpu->next_ip += 1;
    } else if (code[0] == 0xc7) {
        write16(cpu, SLOT, code[4] | code[5] << 8);
        cpu->next_ip += 6;
    } else exit(3);
    return true;
}

static void aot_export(CPUI386 *cpu)
{
    for (int i = 0; i < 8; i++) aot_s.r[i] = cpu->gprx[i].r32;
    for (int i = 0; i < 6; i++) aot_s.sel[i] = cpu->seg[i].sel, aot_s.base[i] = cpu->seg[i].base;
    aot_s.eip = cpu->next_ip;
    aot_s.cc_op = OP_EFLAGS;
}

static u32 native(AotState *s, u32 entry)
{
    CPUI386 *cpu = &machine;
    (void)entry;
    if (faulting()) {
        s->steps -= 1;
        cpu->excno = 0;
        cpu->excerr = 0;
        cpu->cr2 = 0;
        if (scenario == FAULT_SELECTOR) s->sel[3] ^= 1;
        if (scenario == FAULT_BASE) s->base[0] ^= 0x10;
        return AOT_FAULT;
    }
    bool rewrite = scenario == REWRITE || scenario == REWRITE_WRONG;
    u16 flags = scenario == REWRITE_WRONG ? 0x0256 : 0x0246;
    cpu->phys_mem[SLOT] = flags;
    cpu->phys_mem[SLOT + 1] = flags >> 8;
    s->r[4] -= 2;
    s->steps -= rewrite ? 3 : 2;
    s->eip = rewrite ? 9 : 3;
    return AOT_LEAVE;
}

AotFn *const aot_fn[] = {native};
const AotRange aot_range[] = {{CODE, CODE + 16}};
const u16 aot_segs[] = {CODE >> 4};
#define AOT_VERIFY_EXACT
#include "aot_verify.h"

u32 aot_ld8(AotState *s, u32 a) { slow++; return 0; }
u32 aot_load_for_update8(AotState *s, u32 a) { slow++; return 0; }
void aot_st8(AotState *s, u32 a, u32 v) { slow++; }
u32 aot_ld16(AotState *s, u32 a) { slow++; s->fault = slow == 2; return 0x1234; }
u32 aot_ld32(AotState *s, u32 a) { (void)s, (void)a; slow++; return 0; }
u32 aot_load_for_update16(AotState *s, u32 a) { (void)s, (void)a; slow++; return 0; }
u32 aot_load_for_update32(AotState *s, u32 a) { (void)s, (void)a; slow++; return 0; }
void aot_st16(AotState *s, u32 a, u32 v) { (void)s, (void)a, (void)v; slow++; }
void aot_st32(AotState *s, u32 a, u32 v) { (void)s, (void)a, (void)v; slow++; }
int aot_code_store(AotState *s, u32 addr, u32 bytes) { return addr == 0x4ff && bytes == 2; }

static u32 accesses(AotState *s, u32 a)
{
    LOAD();
    COUNT(2);
    FIP(0x20, 0);
    ST16(a, 0xbeef);
    FIP(0x22, 0);
    u32 offset = LD16(AOT_DIRECT_END);
    u32 segment = LD16(AOT_DIRECT_END + 2);
    edi = offset;
    es_base = segment << 4;
    LEAVE();
    WRITE_BACK_AND_RETURN();
}

static int check_veto_and_read_fault(void)
{
    static u8 ram[AOT_DIRECT_END];
    AotState s = {.mem = ram, .code_lo = 0x500, .code_n = 1, .steps = 3};
    if (accesses(&s, 0x4ff) != AOT_INTERP || s.eip != 0x20 || s.steps != 3 ||
        ram[0x4ff] || ram[0x500] || slow) return 1;
    if (accesses(&s, 0x4fd) != AOT_FAULT || s.eip != 0x22 || s.steps != 1 ||
        s.r[7] || s.base[0] || ram[0x4fd] != 0xef || ram[0x4fe] != 0xbe || slow != 2) return 1;
    s.fault = 0;
    return aot_read_for_update16(&s, AOT_DIRECT_END) != 0 || slow != 3;
}

#define ACCESS(name, statement) \
    static void name(AotState *s, u32 a) \
    { \
        u32 ret; u8 *const mem = s->mem; \
        statement; \
        return; \
        goto fault; \
    fault: \
    access_exit: \
    smc: \
        exit(4); \
    }
ACCESS(load16, (void)LD16(a))
ACCESS(load32, (void)LD32(a))
ACCESS(loadw16, (void)LD_FOR_UPDATE16(a))
ACCESS(loadw32, (void)LD_FOR_UPDATE32(a))
ACCESS(store16, ST16(a, 0))
ACCESS(store32, ST32(a, 0))

static int boundary(void)
{
    static u8 ram[AOT_DIRECT_END + 8];
    static const struct { const char *name; void (*access)(AotState *, u32); u32 size; } cases[] = {
        {"LD16", load16, 2}, {"LD32", load32, 4}, {"LD_FOR_UPDATE16", loadw16, 2},
        {"LD_FOR_UPDATE32", loadw32, 4}, {"ST16", store16, 2}, {"ST32", store32, 4},
    };
    AotState s = {.mem = ram, .code_lo = 0x500, .code_n = 1};
    int bad = 0, tried = 0;
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++)
        for (u32 a = AOT_DIRECT_END - 8; a < AOT_DIRECT_END; a++, tried++) {
            slow = 0;
            cases[i].access(&s, a);
            if (a + cases[i].size > AOT_DIRECT_END && !slow) {
                printf("%s at %x stays on the RAM path\n", cases[i].name, a);
                bad++;
            }
        }
    printf("%d boundary accesses, %d wrong\n", tried, bad);
    return bad != 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    while (scenario < SCENARIOS && strcmp(argv[1], scenario_names[scenario])) scenario++;
    if (scenario == SCENARIOS) return 2;
    if (scenario == SHARED) return check_veto_and_read_fault();
    if (scenario == BOUNDARY) return boundary();
    CPUI386 *cpu = &machine;
    static u8 ram[RAM];
    cpu->phys_mem = ram;
    cpu->phys_mem_size = RAM;
    cpu->code16 = true;
    cpu->sp_mask = 0xffff;
    cpu->seg[SEG_CS].sel = CODE >> 4;
    cpu->seg[SEG_CS].base = CODE;
    cpu->seg[SEG_SS].sel = 0x1100;
    cpu->seg[SEG_SS].base = 0x11000;
    cpu->gprx[4].r32 = SLOT + 2 - 0x11000;
    static const u8 divide[] = {0xf7, 0xf3};
    static const u8 flags[] = {0x31, 0xc0, 0x9c, 0xc7, 0x06, 0xfe, 0x1f, 0x46, 0x02};
    if (faulting()) memcpy(ram + CODE, divide, sizeof divide);
    else memcpy(ram + CODE, flags, sizeof flags);
    aot_s.cpu = cpu;
    aot_s.steps = 100;
    aot_run_verified(cpu, 0, 0);
    printf("%s accepted\n", scenario_names[scenario]);
    return 0;
}
