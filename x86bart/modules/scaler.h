static int bart_moves(CPUI386 *cpu, int left) {
    if (!cpu->code16 || cpu->seg[SEG_ES].base != 0xa0000 ||
        cpu->seg[SEG_DS].base > 0x90000 || cpu->seg[SEG_CS].base > 0x90000 ||
        !cpu->cb.iomem_write8 || left <= 0 || !aot_mode_allows_native(cpu))
        return 0;
    u32 ip = cpu->next_ip;
    const u8 *p = cpu->phys_mem + cpu->seg[SEG_CS].base;
    const u8 *ds = cpu->phys_mem + cpu->seg[SEG_DS].base;
    u32 si = cpu->gprx[6].r16, di = cpu->gprx[7].r16;
    u8 val = cpu->gprx[0].r8[0];
    int n = 0;
    while (ip <= 0xfffa && n < left) {
        const u8 *ins = p + ip;
        if (ins[0] == 0x8a && ins[1] == 0x44) {
            val = ds[(u16)(si + (s8)ins[2])];
            ip += 3;
        } else if (ins[0] == 0x26 && ins[1] == 0x88 && ins[2] == 0x85) {
            u16 off = di + ins[3] + (ins[4] << 8);
            cpu->cb.iomem_write8(cpu->cb.iomem, 0xa0000 + off, val);
            ip += 5;
        } else
            break;
        n++;
    }
    if (n) {
        cpu->gprx[0].r8[0] = val;
        cpu->next_ip = ip;
        cpu->ifetch.paddr = 0;
        cpu->cycle += n;
        bart_fused += n;
        insns_interp += n;
    }
    return n;
}
