static bool bart_map_refused(CPUI386 *cpu, u32 entry, u32 value) {
    if (!bart_reject_mode) {
        bart_pte = entry;
        bart_map_value = value;
        bart_reject_mode = cpu->flags;
    }
    return false;
}
static bool aot_paged_ok(CPUI386 *cpu) {
    u32 cr3 = cpu->cr3 & ~0xfffu;
    if (cpu->phys_mem_size < 0xc0000 || cr3 > (u32)cpu->phys_mem_size - 4096)
        return bart_map_refused(cpu, 0xffff, cr3);
    const u32 pde = *(const u32 *)(cpu->phys_mem + cr3);
    if ((pde & 0xa7) != 0x27 ||
        (pde & ~0xfffu) > (u32)cpu->phys_mem_size - 4096)
        return bart_map_refused(cpu, 0xfffe, pde);
    const u32 *pt = (const u32 *)(cpu->phys_mem + (pde & ~0xfffu));
    for (u32 i = 0; i < 0xc0; i++)
        if ((pt[i] & ~0xf98u) != (i << 12 | 0x67))
            return bart_map_refused(cpu, i, pt[i]);
    return true;
}
