#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aot_gen.h"

#define RAM 0x20000u
#define CODE 0x10000u
#define SLOT 0x12ffeu
#define GATES 0x1000u
#define SEG_CS 1
#define SEG_SS 2
#define CPU_RUNNING 0
#define IF 0x200
#define RAM_END 0xa0000u

typedef u32 uword;
typedef struct { uword addr1; } OptAddr;
typedef u32 addr;
typedef struct {
    union { u32 r32; u16 r16; u8 r8[2]; } gprx[8];
    struct { u32 sel, base; } seg[6];
    u32 next_ip, ip, flags, cr0, cr2, sp_mask;
    int excno, excerr, stop, cpl;
    bool code16, intr, repeating;
    long cycle;
    struct {
        void *io, *iomem;
        u8 (*io_read8)(void *, int);
        u16 (*io_read16)(void *, int);
        u32 (*io_read32)(void *, int);
        void (*io_write8)(void *, int, u8);
        void (*io_write16)(void *, int, u16);
        void (*io_write32)(void *, int, u32);
        u8 (*iomem_read8)(void *, uword);
        u16 (*iomem_read16)(void *, uword);
        u32 (*iomem_read32)(void *, uword);
        void (*iomem_write8)(void *, uword, u8);
        void (*iomem_write16)(void *, uword, u16);
        void (*iomem_write32)(void *, uword, u32);
        int (*io_read_string)(void *, int, u8 *, int, int);
        int (*io_write_string)(void *, int, u8 *, int, int);
        bool (*iomem_write_string)(void *, uword, u8 *, int);
        bool (*iomem_fill)(void *, uword, u8, int);
    } cb;
    struct { u32 mask; } cc;
    struct { u32 paddr; } ifetch;
    struct { u32 base; } idt;
    u8 *phys_mem;
    u32 phys_mem_size;
} CPUI386;

static CPUI386 machine;
static AotState aot_s;
static u32 insns_interp, aot_extra;
static unsigned long aot_deadline;
static CPUI386 *aot_cpu;
static unsigned long long aot_map_checks, aot_map_bad, aot_smc_exits;
void (*aot_wrote)(uword, unsigned);
static unsigned slow, writes;
static enum { SHARED, BOUNDARY, FAULT, FAULT_SELECTOR, FAULT_BASE, SAVED, REWRITE, REWRITE_WRONG, INT16, INT32, INT32_WRONG, STI, STRING_OUT, STRING_IN, STRING_OUT_LAST, STRING_IN_LAST, STRING_OUT_WRONG, STRING_IN_WRONG, SCENARIOS } scenario;
static const char *const scenario_names[SCENARIOS] = {
    "shared", "boundary", "fault", "fault-selector", "fault-base", "saved", "rewrite", "rewrite-wrong", "int16", "int32", "int32-wrong",
    "sti", "string-out", "string-in", "string-out-last", "string-in-last", "string-out-wrong", "string-in-wrong",
};

static bool interrupting(void)
{
    return scenario == INT16 || scenario == INT32 || scenario == INT32_WRONG;
}

static bool stringing(void)
{
    return scenario >= STRING_OUT && scenario <= STRING_IN_WRONG;
}

static bool reading(void)
{
    return scenario == STRING_IN || scenario == STRING_IN_LAST || scenario == STRING_IN_WRONG;
}

static u32 interrupted_at(void)
{
    return scenario == STRING_OUT_LAST || scenario == STRING_IN_LAST ? 5 : 3;
}

static bool faulting(void)
{
    return scenario == FAULT || scenario == FAULT_SELECTOR || scenario == FAULT_BASE;
}

static bool translate8r(CPUI386 *cpu, OptAddr *res, int seg, uword addr)
{
    res->addr1 = cpu->seg[seg].base + addr;
    return true;
}
static bool translate_laddr(CPUI386 *cpu, OptAddr *res, int access, uword at, int size, int cpl)
{
    (void)cpu, (void)access, (void)size, (void)cpl;
    res->addr1 = at;
    return true;
}
static u8 load8(CPUI386 *cpu, OptAddr *at) { return cpu->phys_mem[at->addr1]; }
static int get_IOPL(const CPUI386 *cpu) { return cpu->flags >> 12 & 3; }
static void tlb_clear(CPUI386 *cpu) { (void)cpu; }
static void refresh_flags(CPUI386 *cpu) { (void)cpu; }
static void write16(CPUI386 *cpu, u32 at, u16 value)
{
    if (aot_wrote) aot_wrote(at, 2);
    cpu->phys_mem[at] = value;
    cpu->phys_mem[at + 1] = value >> 8;
}

static u32 gate_bytes(void) { return scenario == INT16 ? 2 : 4; }

static u32 passed;
static void pass(void)
{
    if (++passed == interrupted_at()) machine.intr = true;
}
static u8 device_read(void *io, int port) { return pass(), 0x40 + passed; }
static void device_write(void *io, int port, u8 value) { pass(); }

static u32 string_run(CPUI386 *cpu, u32 *count, u32 *index, u32 most)
{
    const bool in = reading();
    u32 done = 0;
    while (*count && done < most) {
        if (in) cpu->phys_mem[SLOT + *index] = cpu->cb.io_read8(cpu->cb.io, 0x22c);
        else cpu->cb.io_write8(cpu->cb.io, 0x22c, cpu->phys_mem[SLOT + *index]);
        ++*index;
        --*count;
        done++;
        if (cpu->intr && (cpu->flags & IF)) break;
    }
    cpu->repeating = *count;
    return done;
}

static bool cpu_exec1(CPUI386 *cpu, int count, long deadline)
{
    (void)count, (void)deadline;
    const u8 *code = cpu->phys_mem + CODE + cpu->next_ip;
    cpu->ip = cpu->next_ip;
    insns_interp++;
    cpu->cycle++;
    if (code[0] == 0xf7) {
        cpu->excno = 0;
        cpu->excerr = 0;
        return false;
    }
    if (code[0] == 0x31) cpu->next_ip += 2;
    else if (code[0] == 0xf3) {
        cpu->cycle += 4 + 5 * string_run(cpu, &cpu->gprx[1].r32, &cpu->gprx[reading() ? 7 : 6].r32, ~0u);
        if (!cpu->repeating) cpu->next_ip += 2;
    }
    else if (code[0] == 0x9c) {
        cpu->gprx[4].r32 -= 2;
        write16(cpu, SLOT, 0x0246);
        cpu->next_ip += 1;
    } else if (code[0] == 0xcd) {
        cpu->gprx[4].r32 -= 3 * gate_bytes();
        write16(cpu, SLOT + 2 - gate_bytes(), 0x0246);
        cpu->next_ip = 0x40;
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
        if (scenario == FAULT_SELECTOR) s->sel[3] ^= 1;
        if (scenario == FAULT_BASE) s->base[0] ^= 0x10;
        return AOT_INTERP;
    }
    if (scenario == STI) {
        s->eflags |= IF;
        s->steps -= 2;
        s->eip = 3;
        return AOT_INTERP;
    }
    if (stringing()) {
        const u32 clocks = 5 + 5 * string_run(cpu, &s->r[1], &s->r[reading() ? 7 : 6], scenario == STRING_OUT_WRONG || scenario == STRING_IN_WRONG ? 2 : ~0u);
        aot_extra += clocks - !cpu->repeating;
        s->steps -= 1 + clocks;
        aot_deadline -= s->steps;
        s->steps = 0;
        s->eip = cpu->repeating ? 2 : 4;
        return cpu->repeating ? AOT_INTERP : AOT_LEAVE;
    }
    if (interrupting()) {
        const u32 at = SLOT + 2 - gate_bytes();
        cpu->phys_mem[at] = scenario == INT32_WRONG ? 0x06 : 0x56;
        cpu->phys_mem[at + 1] = 0x02;
        s->r[4] -= 3 * gate_bytes();
        s->steps -= 2;
        s->eip = 0x40;
        return AOT_LEAVE;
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
#define NATIVE_PROGRAMS
#include "aot_verify.h"

u64 aot_read8(AotState *s, u32 a) { return slow++, AOT_RESULT(0, AOT_CONTINUE); }
u64 aot_read16(AotState *s, u32 a) { return slow++, AOT_RESULT(0x1234, slow == 2 ? AOT_INTERP : AOT_CONTINUE); }
u64 aot_read32(AotState *s, u32 a) { return slow++, AOT_RESULT(0, AOT_CONTINUE); }
u64 aot_modify8(AotState *s, u32 a) { return slow++, AOT_RESULT(0, AOT_CONTINUE); }
u64 aot_modify16(AotState *s, u32 a) { return slow++, AOT_RESULT(0, AOT_CONTINUE); }
u64 aot_modify32(AotState *s, u32 a) { return slow++, AOT_RESULT(0, AOT_CONTINUE); }
u32 aot_write8(AotState *s, u32 a, u32 v) { return slow++, AOT_CONTINUE; }
u32 aot_write16(AotState *s, u32 a, u32 v)
{
    if (a == 0x4ff) return AOT_INTERP;
    writes++;
    if (a < s->ram_end) AOT_M16(s->mem + a) = v;
    else slow++;
    return AOT_CONTINUE;
}
u32 aot_write32(AotState *s, u32 a, u32 v) { return slow++, AOT_CONTINUE; }

static u32 accesses(AotState *s, u32 a)
{
    enum { TABLE = 0xa0000 };
    LOAD();
    COUNT(2);
    FIP(0x20, 0);
    ST16(a, 0xbeef);
    FIP(0x22, 0);
    u32 offset = LD16(TABLE);
    u32 segment = LD16(TABLE + 2);
    edi = offset;
    es_base = segment << 4;
    LEAVE();
    WRITE_BACK_AND_RETURN();
}

static int check_veto_and_read_fault(void)
{
    static u8 ram[RAM_END];
    AotState s = {.mem = ram, .ram_end = RAM_END - 3, .store_from = 0x501, .steps = 3};
    if (accesses(&s, 0x4ff) != AOT_INTERP || s.eip != 0x20 || s.steps != 3 ||
        ram[0x4ff] || ram[0x500] || slow || writes) return 1;
    if (accesses(&s, 0x4fd) != AOT_INTERP || s.eip != 0x22 || s.steps != 2 ||
        s.r[7] || s.base[0] || ram[0x4fd] != 0xef || ram[0x4fe] != 0xbe || slow != 2 || writes != 1) return 1;
    slow = 0;
    return accesses(&s, 0x501) != AOT_INTERP || ram[0x501] != 0xef || ram[0x502] != 0xbe || writes != 1;
}

#define ACCESS(name, statement) \
    static void name(AotState *s, u32 a) \
    { \
        u8 *const mem = s->mem; \
        const u32 ram_end = s->ram_end, store_from = s->store_from; \
        statement; \
        return; \
        goto interp; \
    interp: \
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
    static u8 ram[RAM_END + 8];
    static const struct { const char *name; void (*access)(AotState *, u32); u32 size; } cases[] = {
        {"LD16", load16, 2}, {"LD32", load32, 4}, {"LD_FOR_UPDATE16", loadw16, 2},
        {"LD_FOR_UPDATE32", loadw32, 4}, {"ST16", store16, 2}, {"ST32", store32, 4},
    };
    AotState s = {.mem = ram, .ram_end = RAM_END - 3, .store_from = 0x501};
    int bad = 0, tried = 0;
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++)
        for (u32 a = RAM_END - 8; a < RAM_END; a++, tried++) {
            slow = 0;
            cases[i].access(&s, a);
            if (a + cases[i].size > RAM_END && !slow) {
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
    static const u8 interrupt[] = {0x31, 0xc0, 0xcd, 0x21};
    static const u8 enable[] = {0x31, 0xc0, 0xfb, 0x31, 0xc0};
    static const u8 string[] = {0x31, 0xc0, 0xf3, 0x6e};
    if (interrupting()) {
        memcpy(ram + CODE, interrupt, sizeof interrupt);
        cpu->cr0 = 1;
        cpu->idt.base = GATES;
        ram[GATES + 0x21 * 8 + 5] = gate_bytes() == 4 ? 0x8e : 0x86;
    } else if (scenario == STI) memcpy(ram + CODE, enable, sizeof enable);
    else if (stringing()) {
        memcpy(ram + CODE, string, sizeof string);
        if (reading()) ram[CODE + 3] = 0x6c;
        cpu->gprx[1].r32 = 5;
        cpu->flags = aot_s.eflags = IF;
        cpu->cb.io_read8 = device_read;
        cpu->cb.io_write8 = device_write;
    } else if (faulting()) memcpy(ram + CODE, divide, sizeof divide);
    else memcpy(ram + CODE, flags, sizeof flags);
    aot_cpu = cpu;
    aot_s.steps = 100;
    aot_run_verified(cpu, aot_fn[0], 0, 0);
    if (stringing() && (!cpu->intr || passed != interrupted_at())) return 1;
    printf("%s accepted\n", scenario_names[scenario]);
    return 0;
}
