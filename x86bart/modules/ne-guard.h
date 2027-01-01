static bool bart_ne_ram(CPUI386 *cpu, u32 page)
{
    return (page < 0xa0000 || page >= 0x100000) &&
        cpu->phys_mem_size >= 4096 && page <= (u32)cpu->phys_mem_size - 4096;
}

static const u8 *bart_ne_page(CPUI386 *cpu, u32 lin, u32 n)
{
    u32 root = cpu->cr3 & ~4095u, off = lin & 4095u;
    if (!n || n > 4096 - off || !bart_ne_ram(cpu, root)) return NULL;
    const u32 *pd = (const u32 *)(cpu->phys_mem + cpui386_host(root));
    u32 pde = pd[lin >> 22], table = pde & ~4095u;
    if ((pde & 0x85) != 5 || !bart_ne_ram(cpu, table)) return NULL;
    const u32 *pt = (const u32 *)(cpu->phys_mem + cpui386_host(table));
    u32 pte = pt[(lin >> 12) & 1023], page = pte & ~4095u;
    if ((pte & 5) != 5 || !bart_ne_ram(cpu, page)) return NULL;
    return cpu->phys_mem + cpui386_host(page) + off;
}
