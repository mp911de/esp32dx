static bool aot_paged_ok(CPUI386 *cpu) {
    u32 cr3 = cpu->cr3 & ~0xfffu;
    if (cpu->phys_mem_size < 0xc0000 || cr3 > (u32)cpu->phys_mem_size - 4096)
        return false;
    const u32 pde = *(const u32 *)(cpu->phys_mem + cpui386_host(cr3));
    if ((pde & 0xa7) != 0x27 ||
        (pde & ~0xfffu) > (u32)cpu->phys_mem_size - 4096)
        return false;
    const u32 *pt = (const u32 *)(cpu->phys_mem + cpui386_host(pde & ~0xfffu));
    for (u32 i = 0; i < 0xc0; i++)
        if ((pt[i] & ~0xf98u) != (i << 12 | 0x67))
            return false;
    return true;
}
