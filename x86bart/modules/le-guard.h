static bool le_flat_kernel(CPUI386 *cpu) {
  const struct I386Segment *cs = &cpu->seg[SEG_CS];
  return !cpu->code16 && !cpu->cpl && !(cpu->flags & (VM | TF | 0x10000)) &&
         (cpu->cr0 & 1) && (cs->flags & 0x40fc) == 0x4098 && !(cs->sel & 7) && !cs->base &&
         (cs->limit == 0xffffffffu);
}
static bool le_flat_user(CPUI386 *cpu) {
  const struct I386Segment *cs = &cpu->seg[SEG_CS];
  return !cpu->code16 && cpu->cpl == 3 && !(cpu->flags & (VM | TF | 0x10000)) &&
         (cpu->cr0 & 0x80000001u) == 0x80000001u && (cs->flags & 0x40fc) == 0x40f8 &&
         !cs->base && cs->limit == 0xffffffffu;
}
static const u8 *le_page(CPUI386 *cpu, u32 address, u32 count) {
  u32 root = cpu->cr3 & ~4095u, off = address & 4095;
  if (!count || count > 4096 - off)
    return NULL;
  if (!(cpu->cr0 & 0x80000000u))
    return bart_ne_ram(cpu, address - off) ? cpu->phys_mem + address : NULL;
  if (!bart_ne_ram(cpu, root))
    return NULL;
  u32 pde = ((u32 *)(cpu->phys_mem + cpui386_host(root)))[address >> 22], pt = pde & ~4095u;
  if ((pde & 129) != 1 || !bart_ne_ram(cpu, pt))
    return NULL;
  u32 pte = ((u32 *)(cpu->phys_mem + cpui386_host(pt)))[(address >> 12) & 1023],
      pg = pte & ~4095u;
  if (!(pte & 1) || !bart_ne_ram(cpu, pg))
    return NULL;
  return cpu->phys_mem + cpui386_host(pg) + off;
}
