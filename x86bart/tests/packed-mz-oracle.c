#include "i386.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned read_word(const unsigned char *p)
{
    return p[0] | p[1] << 8;
}

int main(int argc, char **argv)
{
    if (argc != 7) return 2;
    unsigned load = strtoul(argv[2], NULL, 0), psp = load - 16;
    unsigned cs = strtoul(argv[3], NULL, 0), ip = strtoul(argv[4], NULL, 0);
    size_t size = strtoul(argv[5], NULL, 0);
    if (load < 16 || load > 0xa000 || size > 0xa0000 - 16 * load) return 2;
    FILE *f = fopen(argv[1], "rb");
    unsigned char hdr[28];
    if (!f || fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) || memcmp(hdr, "MZ", 2)) return 2;
    unsigned last = read_word(hdr + 2), pages = read_word(hdr + 4), header = 16 * read_word(hdr + 8);
    if (!pages || last > 511 || header < sizeof(hdr) || read_word(hdr + 6)) return 2;
    size_t end = (pages - 1) * 512u + (last ? last : 512);
    if (header >= end || end - header > 0xa0000 - 16 * load) return 2;
    unsigned char *mem = calloc(1, 0x110000);
    if (!mem || fseek(f, header, SEEK_SET) || fread(mem + 16 * load, 1, end - header, f) != end - header) return 2;
    fclose(f);
    mem[16 * psp] = 0xcd;
    mem[16 * psp + 1] = 0x20;
    mem[16 * psp + 3] = 0xa0;
    CPUI386 *cpu = cpui386_new(3, (char *)mem, 0x110000, NULL);
    cpui386_reset(cpu);
    if (!set_seg(cpu, SEG_CS, (load + read_word(hdr + 22)) & 0xffff) ||
        !set_seg(cpu, SEG_SS, (load + read_word(hdr + 14)) & 0xffff) ||
        !set_seg(cpu, SEG_DS, psp) || !set_seg(cpu, SEG_ES, psp)) return 2;
    cpu->next_ip = read_word(hdr + 20);
    cpu->gprx[4].r32 = read_word(hdr + 16);
    cpu->flags = 0x202;
    for (unsigned step = 0; step < 8000000; step++) {
        unsigned pc = cpu->seg[SEG_CS].base + cpu->next_ip;
        if (pc >= 0xa0000) return 1;
        unsigned char op = mem[pc];
        if (op == 0xcd || op == 0xcc || (op >= 0xe4 && op <= 0xe7) || (op >= 0xec && op <= 0xef)) return 1;
        if (!cpu_exec1(cpu, 1, cpu->cycle + 1)) return 1;
        if (cpu->seg[SEG_CS].sel == ((load + cs) & 0xffff) && cpu->next_ip == ip) {
            FILE *out = fopen(argv[6], "wb");
            if (!out || fwrite(mem + 16 * load, 1, size, out) != size || fclose(out)) return 2;
            return 0;
        }
    }
    return 1;
}
