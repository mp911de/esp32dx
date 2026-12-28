static bool bart_hma_range_ok(CPUI386 *cpu, u32 pos, u32 n)
{
    u32 cs = cpu->seg[SEG_CS].sel, base = cpu->seg[SEG_CS].base;
    if (!n || n > 0xfff0 || pos < 0x100000 || pos > 0x10fff0 - n ||
        cpu->phys_mem_size < pos + n || !cpu->code16 || base != cs * 16u ||
        pos < base || pos - base + n - 1 > 0xffff ||
        pos - base + n - 1 > cpu->seg[SEG_CS].limit || rom_hole(cpu, pos, n))
        return false;
    if (!(cpu->cr0 & (CR0_PG | 1))) return !(cpu->flags & VM);
    return (cpu->cr0 & (CR0_PG | 1)) == (CR0_PG | 1) &&
           (cpu->flags & (VM | 0x3000u)) == (VM | 0x3000u) && cpu->cpl == 3;
}
static bool bart_hma_page_ok(CPUI386 *cpu, u32 addr, bool fetched)
{
    u32 limit = cpu->phys_mem_size - 4096, dir = cpu->cr3 & ~4095u;
    if (dir > limit || !direct_page(cpu, dir)) return false;
    u32 pde = pload32(cpu, dir);
    u32 tab = pde & ~4095u, pg = addr >> 12;
    if ((pde & 0x81u) != 1 || tab > limit || !direct_page(cpu, tab)) return false;
    u8 *pd, *pt;
    uword frame;
    int (*rights)[2];
    if (page_walk(cpu, pg, 3, 1, &pd, &pt, &frame, &rights) != -1 ||
        frame != (pg << 12) || (fetched && !(*pd & *pt & 0x20))) return false;
    struct tlb_entry *e = &cpu->tlb.tab[pg % tlb_size];
    if (e->lpgno == pg && (e->xaddr || e->pte_lookup[1][0])) return false;
    if (cpu->ifetch.laddr == (pg << 12) && cpu->ifetch.xaddr) return false;
    ftlb_check(cpu);
    struct ftlb_entry *f = &ftlb[pg & (FTLB_N - 1)];
    return f->rtag != pg || f->delta == (uintptr_t)cpu->phys_mem;
}
static bool bart_hma_span_ok(CPUI386 *cpu, u32 pos, u32 n)
{
    if (!bart_hma_range_ok(cpu, pos, n)) return false;
    u32 last = pos + n - 1;
    if (cpu->cr0 & CR0_PG) {
        for (u32 pg = pos >> 12; pg <= (last >> 12); pg++)
            if (!bart_hma_page_ok(cpu, pg << 12, n <= 3)) return false;
        return true;
    }
    struct fast_win w;
    return fast_window(cpu, pos - cpu->seg[SEG_CS].base, &w) &&
           w.pc == cpu->phys_mem + pos && w.pc + n - 1 < w.lo + w.len + 15;
}
static bool bart_hma_function_ok(CPUI386 *cpu, u32 row)
{
    static unsigned generation;
    static u32 accepted;
    if (generation != tlb_gen) generation = tlb_gen, accepted = 0;
    do {
        u32 pos = aot_range[row].lo + (aot_s.rs << 4), n = aot_range[row].hi - aot_range[row].lo;
        if (!bart_hma_range_ok(cpu, pos, n)) return false;
        for (u32 pg = pos >> 12; (cpu->cr0 & CR0_PG) && pg <= (pos + n - 1) >> 12; pg++) {
            if (accepted >> (pg & 31) & 1) continue;
            if (!bart_hma_page_ok(cpu, pg << 12, true)) return false;
            accepted |= 1u << (pg & 31);
        }
    } while ((row = aot_range[row].more));
    return true;
}
