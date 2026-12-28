static u16 bart_u16(const u8 *p)
{
    return (u16)(p[0] | (u16)p[1] << 8);
}

static u16 bart_hint_word(const BartHint *hint, unsigned slot)
{
    return bart_u16((const u8 *)&hint->segs[slot]);
}

static bool bart_ne_ram(CPUI386 *cpu, u32 page)
{
    return (page < 0xa0000 || page >= 0x100000) &&
        cpu->phys_mem_size >= 4096 && page <= (u32)cpu->phys_mem_size - 4096;
}

static const u8 *bart_ne_lookup(CPUI386 *cpu, u32 lin, u32 n, bool accessed)
{
    u32 root = cpu->cr3 & ~4095u, off = lin & 4095u;
    if (!n || n > 4096 - off || !bart_ne_ram(cpu, root)) return NULL;
    const u32 *pd = (const u32 *)(cpu->phys_mem + root);
    u32 pde = pd[lin >> 22], table = pde & ~4095u;
    u32 required = accessed ? 0x25 : 5;
    if ((pde & (required | 0x80)) != required || !bart_ne_ram(cpu, table)) return NULL;
    const u32 *pt = (const u32 *)(cpu->phys_mem + table);
    u32 pte = pt[(lin >> 12) & 1023], page = pte & ~4095u;
    if ((pte & required) != required || !bart_ne_ram(cpu, page)) return NULL;
    return cpu->phys_mem + page + off;
}

static const u8 *bart_ne_page(CPUI386 *cpu, u32 lin, u32 n)
{
    return bart_ne_lookup(cpu, lin, n, false);
}

static bool bart_ne_probe_width(CPUI386* cpu, const BartHint* hint, u32 ip,
								const u8* fetched, u32 n, u16 mode,
								unsigned width) {
	const struct I386Segment *cs = &cpu->seg[SEG_CS];
    if (bart_hint_word(hint, HINT_MODE) != mode || (cpu->cr0 & 0x80000001u) != 0x80000001u ||
        (cpu->flags & 0x30100) || !cpu->code16 || cpu->cpl != 3 || (cs->sel & 7) != 7 ||
        (cs->flags & 0x40fc) != 0xf8 || n == 0 || n > 3 || ip >= 65536 - n ||
        cs->base > 0xffffffffu - cs->limit || ip + n - 1 > cs->limit ||
        bart_hint_word(hint, HINT_NE_LAST) > cs->limit || ip + n - 1 > bart_hint_word(hint, HINT_NE_LAST) ||
        bart_ne_page(cpu, cs->base + ip, n) != fetched) return false;
    for (unsigned i = 0; i < 3; i++) {
        u32 pos = bart_hint_word(hint, HINT_NE_ANCHORS + i);
		if (pos + width - 1 > bart_hint_word(hint, HINT_NE_LAST)) {
			return false;
		}
		const u8* bytes = bart_ne_page(cpu, cs->base + pos, width);
		if (!bytes || memcmp(bytes, (const u8 *)(hint->segs + HINT_NE_KEYS) + 16 * i, width)) {
			return false;
		}
	}
    return true;
}

static bool bart_ne_probe_mode(CPUI386* cpu, const BartHint* hint, u32 ip,
							   const u8* fetched, u32 n, u16 mode) {
	return bart_ne_probe_width(cpu, hint, ip, fetched, n, mode, 16);
}

static bool bart_ne_probe(CPUI386 *cpu, const BartHint *hint, u32 ip, const u8 *fetched, u32 n) {
    return bart_ne_probe_mode(cpu,hint,ip,fetched,n,BART_WIN16);
}

static bool bart_ne_step(CPUI386 *cpu, u32 ip, const u8 *fetched, u32 n)
{
    if (!bart || !bart_ne_probe(cpu, &bart->hint, ip, fetched, n)) return false;
    if ((fetched[0] >= 0xb8 && fetched[0] <= 0xbf) ? n != 3 : n != 1) return false;
    AotState s = {.eip = ip, .steps = 1, .mem = (u8 *)fetched};
    for (int i = 0; i < 8; i++) s.r[i] = cpu->gprx[i].r32;
    if (bart->fn[0](&s, 0x4e45u) != AOT_LEAVE || s.steps || s.eip != ip + n) return false;
    for (int i = 0; i < 8; i++) cpu->gprx[i].r32 = s.r[i];
    return true;
}
