static bool bart_cpu_allows_driver(CPUI386 *cpu)
{
    if ((cpu->cr0 & (CR0_PG | 1)) || (cpu->flags & (VM | TF | 0x10000)) ||
        cpu->cpl || !cpu->code16 || cpu->sp_mask != 0xffff ||
        cpu->phys_mem_size < AOT_DIRECT_END || rom_hole(cpu, 0, AOT_DIRECT_END) ||
        (cpu->intr && (cpu->flags & IF)))
        return false;
    for (unsigned i = SEG_ES; i <= SEG_DS; i++) {
        const struct I386Segment *s = &cpu->seg[i];
        if (s->sel > 0xffff || s->base != s->sel * 16u ||
            s->limit != 0xffff || s->flags != 0x93)
            return false;
    }
    return true;
}
