#include "fast/fast.c"
#include <assert.h>

uint32_t i8257_memory_writes;

uint8_t *pc_text_window(void *iomem, uint32_t addr, uint32_t len, int write) {
    abort();
}

typedef struct {
    unsigned n;
    u32 addr[3];
    u8 val[3];
} Writes;

static void record(void *opaque, uword address, u8 value) {
    Writes *writes = opaque;
    assert(writes->n < 3);
    writes->addr[writes->n] = address;
    writes->val[writes->n++] = value;
}

static void check_block(CPUI386 *cpu, const char *path, bool vectors) {
    size_t bytes = 0;
    bart_hold(bart_load(path, &bytes));
    assert(bart && AOT_FUNCS > 241 && aot_range[241].lo == 0x1e177);
    u8 *snapshot = malloc(0x200000);
    u8 *mem = cpu->phys_mem;
    for (unsigned trial = 0; trial < 32; trial++) {
        u32 state[22];
        u32 shift = trial & 1 ? 13 : 0;
        u16 data = trial & 2 ? 0x400 : 0x470e;
        for (int variant = 0; variant < 2; variant++) {
            cpui386_reset(cpu);
            assert(set_seg(cpu, SEG_CS, 0x1de8 + shift));
            assert(set_seg(cpu, SEG_SS, data));
            assert(set_seg(cpu, SEG_DS, data));
            cpu->next_ip = 0x2f7;
            memset(mem, 0, 0x200000);
            memcpy(mem + 0x1e177 + shift * 16, aot_image + 0x1e177 - AOT_LO, 41);
            for (int r = 0; r < 8; r++)
                cpu->gprx[r].r32 = 0x456789ab + r * 71 + trial;
            cpu->gprx[4].r16 = 0x9000;
            for (unsigned k = 0; k < 0x10000; k++)
                mem[data * 16 + k] = (u8)((trial * 1789 + 137) * k >> 6);
            if (!variant) {
                for (int i = 0; i < 15; i++)
                    assert(cpu_exec1(cpu, 1, cpu->cycle + 1));
                refresh_flags(cpu);
                assert(cpu->next_ip == 0xf);
                memcpy(snapshot, mem, 0x200000);
            } else {
                aot_s.rs = shift;
                aot_import(cpu);
                aot_s.steps = 15;
                if (vectors) {
                    fwrite(&aot_s, 1, 124, stdout);
                    fwrite(mem, 1, 0x200000, stdout);
                }
                assert(aot_fn[241](&aot_s, 0) == AOT_CHAIN);
                assert(aot_s.steps == 0 && aot_s.next == 238u << 16);
                aot_export(cpu);
                assert(!memcmp(snapshot, mem, 0x200000));
                if (vectors) {
                    fwrite(&aot_s, 1, 124, stdout);
                    fwrite(snapshot, 1, 0x200000, stdout);
                }
            }
            u32 observed[22] = {cpu->next_ip, cpu->flags};
            for (int i = 0; i < 8; i++)
                observed[2 + i] = cpu->gprx[i].r32;
            for (int i = 0; i < 6; i++) {
                observed[10 + i] = cpu->seg[i].sel;
                observed[16 + i] = cpu->seg[i].base;
            }
            if (variant)
                assert(!memcmp(state, observed, sizeof(state)));
            else
                memcpy(state, observed, sizeof(state));
        }
    }
    free(snapshot);
    puts("32 Wolf3D call blocks matched tiny386 registers, flags, segments, IP and 2 MiB RAM.");
}

int main(int argc, char **argv) {
    u8 *mem = calloc(1, 0x200000);
    CPUI386 *cpu = cpui386_new(3, (char *)mem, 0x200000, NULL);
    if (argc > 1)
        check_block(cpu, argv[1], argc == 3 && !strcmp(argv[2], "--vectors"));
    const u8 code[] = {0x8a, 0x44, 0xff, 0x26, 0x88, 0x85, 0,    10,
                       0x26, 0x88, 0x85, 80,   10,   0x8a, 0x44, 2,
                       0x26, 0x88, 0x85, 160,  10,   0xcb};
    memcpy(mem + 0x10000, code, sizeof(code));
    mem[0x2ffff] = 0x23;
    mem[0x20002] = 0x56;
    cpu->cb.iomem_write8 = record;
    for (int steps = 1; steps <= 5; steps++) {
        Writes w[2] = {0};
        u32 registers[2][8], flags[2], ip[2];
        for (int variant = 0; variant < 2; variant++) {
            cpui386_reset(cpu);
            cpu->next_ip = 0;
            assert(set_seg(cpu, SEG_CS, 0x1000));
            assert(set_seg(cpu, SEG_DS, 0x2000));
            assert(set_seg(cpu, SEG_ES, 0xa000));
            cpu->gprx[0].r32 = 0x456789ab;
            cpu->gprx[7].r16 = 0xfffe;
            cpu->cb.iomem = &w[variant];
            if (variant)
                assert(bart_moves(cpu, steps) == steps);
            else
                for (int i = 0; i < steps; i++)
                    assert(cpu_exec1(cpu, 1, cpu->cycle + 1));
            for (int i = 0; i < 8; i++)
                registers[variant][i] = cpu->gprx[i].r32;
            flags[variant] = cpu->flags;
            ip[variant] = cpu->next_ip;
        }
        assert(!memcmp(w, w + 1, sizeof(Writes)));
        assert(!memcmp(registers[0], registers[1], sizeof(registers[0])));
        assert(flags[0] == flags[1] && ip[0] == ip[1]);
    }
    assert(!bart_moves(cpu, 1));
    mem[0x10000] = 0xcb;
    cpu->next_ip = 0;
    assert(!bart_moves(cpu, 1));
    bart_watch_lo = 0x10000;
    bart_watch_hi = 0x11000;
    ftlb_flush(cpu);
    bart_dirty = false;
    assert(ftlb_miss(cpu, 0x10001, 1, 1));
    assert(bart_dirty && ftlb[16].wtag != 16);
    bart_dirty = false;
    pstore16(cpu, 0xffff, 42);
    assert(bart_dirty);
    cpu->cr3 = 0xfffff000;
    assert(!aot_paged_ok(cpu));
    cpu->cr3 = 0;
    u32 *pt = (u32 *)(mem + 4096);
    *(u32 *)mem = 0xfffff067;
    assert(!aot_paged_ok(cpu));
    *(u32 *)mem = 0x1067;
    for (unsigned i = 0; i < 192; i++)
        pt[i] = (i << 12) | 0x67;
    assert(aot_paged_ok(cpu));
    pt[179] ^= 0x40;
    assert(!aot_paged_ok(cpu));
    puts("5 MOV prefixes matched tiny386 registers, flags, IP and VGA writes. "
         "RETF, write notification and mapping checks passed.");
    return 0;
}
