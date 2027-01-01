static noinline bool bart_hma_page_ok(CPUI386 *cpu, u32 addr)
{
    u32 limit = cpu->phys_mem_size - 4096, dir = cpu->cr3 & ~4095u;
    if (dir > limit || !direct_page(cpu, dir)) return false;
    u32 pde = pload32(cpu, cpui386_phys_to_host(dir));
    u32 tab = pde & ~4095u, pg = addr >> 12;
    if ((pde & 0x81u) != 1 || tab > limit || !direct_page(cpu, tab)) return false;
    u8 *pd, *pt;
    uword frame;
    int (*rights)[2];
    if (page_walk(cpu, pg, 3, 1, &pd, &pt, &frame, &rights) != -1 ||
        frame != (pg << 12)) return false;
    struct tlb_entry *e = &cpu->tlb.tab[pg % tlb_size];
    if (e->lpgno == pg && (e->xaddr || e->pte_lookup[1][0])) return false;
    if (cpu->ifetch.laddr == (pg << 12) && cpu->ifetch.xaddr) return false;
    ftlb_check(cpu);
    struct ftlb_entry *f = &ftlb[pg & (FTLB_N - 1)];
    return f->rtag != pg || f->delta == (uintptr_t)cpu->phys_mem;
}
