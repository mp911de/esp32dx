static bool bundle_descriptor(CPUI386* cpu, unsigned sel,
							  struct I386Segment* d) {
	const struct I386Segment* ldt = &cpu->seg[SEG_LDT];
	unsigned off = sel & 0xfff8;
	if ((sel & 7) != 7 || off + 7 > ldt->limit ||
		ldt->base > UINT32_MAX - off - 7) {
		return false;
	}
	const u8* p = le_page(cpu, ldt->base + off, 8);
	if (!p) {
		return false;
	}
	u32 a, b;
	memcpy(&a, p, 4);
	memcpy(&b, p + 4, 4);
	*d = decode_segment(sel, a, b);
	return d->base <= UINT32_MAX - d->limit;
}
static bool bundle_owner_read(CPUI386* cpu, const struct I386Segment* d,
							  unsigned off, void* out, unsigned n) {
	if (!n || off > d->limit || n - 1 > d->limit - off) {
		return false;
	}
	u8* dest = out;
	while (n) {
		u32 addr = d->base + off;
		unsigned len = 4096 - (addr & 4095);
		if (len > n) {
			len = n;
		}
		const u8* p = bart_ne_page(cpu, addr, len);
		if (!p) {
			return false;
		}
		memcpy(dest, p, len);
		n -= len;
		off += len;
		dest += len;
	}
	return true;
}
static bool bundle_sibling(CPUI386* cpu, const NeBundle* b,
						   const struct I386Segment* d, unsigned table,
						   unsigned i) {
	const NeBundleSegment* r = &b->rows[i];
	struct I386Segment code;
	u8 row[10], key[16];
	if (r->width ||
		!bundle_owner_read(cpu, d, table + 10 * (r->ordinal - 1), row,
						   sizeof(row)) ||
		(bart_ne_word(row + 4) & 1) ||
		(u16)(r->last + 1) != bart_ne_word(row + 2)) {
		return false;
	}
	unsigned sel = bart_ne_word(row + 8) | 1;
	if (sel == cpu->seg[SEG_CS].sel || !bundle_descriptor(cpu, sel, &code) ||
		(code.flags & 0x40fc) != 0xf8 || code.limit < r->last) {
		return false;
	}
	for (unsigned j = 0; j < 3; j++) {
		if (!bundle_owner_read(cpu, &code, r->pos[j], key, sizeof(key)) ||
			memcmp(key, r->key + 16 * j, sizeof(key))) {
			return false;
		}
	}
	return true;
}
static bool bundle_owner_at(CPUI386* cpu, NeBundle* b, const NeBundleSegment* r,
							unsigned sel) {
	struct I386Segment d;
	if (!bundle_descriptor(cpu, sel, &d) || (d.flags & 0xc0fc) != 0xf0 ||
		d.limit < 63) {
		return false;
	}
	u8 h[64], name[14], row[10];
	if (!bundle_owner_read(cpu, &d, 0, h, sizeof(h)) ||
		bart_ne_word(h) != 0x454e || !bart_ne_word(h + 2)) {
		return false;
	}
	unsigned count = b->head.image_segments, len = b->head.name_size;
	unsigned table = bart_ne_word(h + 34), names = bart_ne_word(h + 38);
	if (!len || len >= sizeof(name) || !r->ordinal || r->ordinal > count ||
		count != bart_ne_word(h + 28) || table < 64 ||
		table + 10 * count > bart_ne_word(h + 36) ||
		!bundle_owner_read(cpu, &d, names, name, len + 1) || name[0] != len ||
		memcmp(name + 1, b->head.name, len) ||
		!bundle_owner_read(cpu, &d, table + 10 * (r->ordinal - 1), row,
						   sizeof(row))) {
		return false;
	}
	if ((bart_ne_word(row + 4) & 1) ||
		(u16)(r->last + 1) != bart_ne_word(row + 2) ||
		(bart_ne_word(row + 8) | 1) != cpu->seg[SEG_CS].sel ||
		(r->width && (bart_ne_word(row) != bart_ne_word(r->key + 12) ||
					  bart_ne_word(row + 6) != bart_ne_word(r->key + 14)))) {
		return false;
	}
	if (b->sibling < b->head.count &&
		bundle_sibling(cpu, b, &d, table, b->sibling)) {
		return true;
	}
	for (unsigned i = 0; i < b->head.count; i++) {
		if (bundle_sibling(cpu, b, &d, table, i)) {
			b->sibling = i;
			return true;
		}
	}
	return false;
}
static bool bundle_owned(CPUI386* cpu, NeBundle* b, const NeBundleSegment* r) {
	if (!b->head.name_size || b->head.name_size > sizeof(b->head.name)) {
		return false;
	}
	struct I386Segment current;
	const struct I386Segment* cs = &cpu->seg[SEG_CS];
	if (!bundle_descriptor(cpu, cs->sel, &current) ||
		current.base != cs->base || current.limit != cs->limit ||
		(current.flags & 0x40fc) != 0xf8) {
		return false;
	}
	if (b->owner_selector && bundle_owner_at(cpu, b, r, b->owner_selector)) {
		return true;
	}
	unsigned max = cpu->seg[SEG_LDT].limit;
	if (max > 65535) {
		max = 65535;
	}
	for (unsigned sel = 7; sel <= max; sel += 8) {
		if (bundle_owner_at(cpu, b, r, sel)) {
			b->owner_selector = sel;
			return true;
		}
	}
	return false;
}
