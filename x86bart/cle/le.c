#include <stdbool.h>

#include "internal.h"

enum {
	LE_HEADER = 0x84,
	LE_OBJECT = 24,
	LE_PAGE = 4096,
	LE_ZERO_PAGE = 3,
	LE_EXECUTABLE = 4,
	LE_32BIT = 0x2000
};
enum {
	LE_OFFSET16 = 5,
	LE_OFFSET32 = 7,
	LE_RELATIVE32 = 8,
	LE_LIST = 32,
	LE_ADDEND32 = 0x10,
	W3_HEADER = 16,
	W3_MEMBER = 16,
	MZ_HEADER = 64,
	BW_NEXT = 0x1c,
	PMW1_HEADER = 40,
	PMW1_FIXUP = 10
};

struct site {
	int64_t offset;
	uint32_t object, addend, width;
	bool relative;
};

struct module {
	const uint8_t* data;
	size_t size;
	const uint8_t* header;
	size_t header_size;
	const uint8_t* object;
	uint32_t objects, pages, last_page;
	const uint8_t *page_map, *fixup_page, *record;
	uint64_t logical, physical;
	uint32_t records, entry_object, entry;
	bool pmw1, packed;
};

static const char memory[] = "out of memory",
				  table[] = "LE table or page outside the file",
				  outside[] = "PMW1 table or data outside the file",
				  unpack[] = "PMW1 data does not unpack";

static bool inside(uint64_t start, uint64_t size, uint64_t end) {
	return start <= end && size <= end - start;
}

static bool grow(void* list, size_t count, size_t each) {
	if (count & (count + 1)) {
		return true;
	}
	void* old;
	memcpy(&old, list, sizeof old);
	void* grown = realloc(old, (2 * count + 2) * each);
	if (grown) {
		memcpy(list, &grown, sizeof grown);
	}
	return grown != NULL;
}

static bool is_code(const uint8_t* object) {
	uint32_t flags = cle_u32(object + 8);
	return flags & LE_EXECUTABLE && flags & LE_32BIT;
}

static int by_offset(const void* a, const void* b) {
	const struct site *x = a, *y = b;
	return (x->offset > y->offset) - (x->offset < y->offset);
}

static int by_entry(const void* a, const void* b) {
	const uint32_t *x = a, *y = b;
	int segment = (x[0] > y[0]) - (x[0] < y[0]);
	return segment ? segment : (x[1] > y[1]) - (x[1] < y[1]);
}

static const char* open_module(struct module* m) {
	const uint8_t* h = m->header;
	if (m->header_size < LE_HEADER) {
		return table;
	}
	unsigned cpu = cle_u16(h + 8);
	if (memcmp(h, "LE\0\0\0\0\0\0", 8) || cpu < 2 || cpu > 4) {
		return "expected an Intel LE module";
	}
	m->pages = cle_u32(h + 0x14);
	m->last_page = cle_u32(h + 0x2c);
	m->objects = cle_u32(h + 0x44);
	m->entry_object = cle_u32(h + 0x18);
	m->entry = cle_u32(h + 0x1c);
	m->physical = cle_u32(h + 0x80);
	if (cle_u32(h + 0x28) != LE_PAGE || m->last_page > LE_PAGE) {
		return "unsupported LE page size";
	}
	if (!m->last_page) {
		m->last_page = LE_PAGE;
	}
	if (!inside(cle_u32(h + 0x40), (uint64_t)m->objects * LE_OBJECT,
				m->header_size)) {
		return table;
	}
	m->object = h + cle_u32(h + 0x40);
	for (uint32_t i = 0; i < m->objects; i++) {
		const uint8_t* o = m->object + LE_OBJECT * (size_t)i;
		uint64_t first = cle_u32(o + 12), count = cle_u32(o + 16),
				 size = cle_u32(o);
		if (!size || (is_code(o) && size > CLE_FLAT32_SEGMENT) ||
			(count && (!first || size <= (count - 1) * LE_PAGE))) {
			return "unsupported LE object span";
		}
		if (count && first + count - 1 > m->logical) {
			m->logical = first + count - 1;
		}
	}
	if (!inside(cle_u32(h + 0x48), 4 * m->logical, m->header_size)) {
		return table;
	}
	m->page_map = h + cle_u32(h + 0x48);
	if (m->physical < (size_t)(h - m->data)) {
		return "LE data page offset precedes its module";
	}
	int64_t stored = ((int64_t)m->pages - 1) * LE_PAGE + m->last_page;
	if (stored < 0 || !inside(m->physical, (uint64_t)stored, m->size)) {
		return table;
	}
	if (!inside(cle_u32(h + 0x68), 4 * ((uint64_t)m->pages + 1),
				m->header_size)) {
		return table;
	}
	m->fixup_page = h + cle_u32(h + 0x68);
	m->records = cle_u32(m->fixup_page + 4 * (size_t)m->pages);
	if (!inside(cle_u32(h + 0x6c), m->records, m->header_size)) {
		return table;
	}
	m->record = h + cle_u32(h + 0x6c);
	return NULL;
}

static const char* open_pmw1(struct module* m) {
	const uint8_t* h = m->header;
	if (m->header_size < PMW1_HEADER) {
		return outside;
	}
	uint32_t objects = cle_u32(h + 0x18), records = cle_u32(h + 0x20);
	m->pmw1 = true;
	m->packed = cle_u16(h + 6) & 1;
	m->entry_object = cle_u32(h + 8);
	m->entry = cle_u32(h + 12);
	m->objects = cle_u32(h + 0x1c);
	m->physical = cle_u32(h + 0x24);
	if (!inside(objects, (uint64_t)m->objects * LE_OBJECT, m->header_size) ||
		records > m->physical || m->physical > m->header_size) {
		return outside;
	}
	m->object = h + objects;
	m->record = h + records;
	m->records = (uint32_t)m->physical - records;
	for (uint32_t i = 0; i < m->objects; i++) {
		const uint8_t* o = m->object + LE_OBJECT * (size_t)i;
		if (!cle_u32(o) || (is_code(o) && cle_u32(o) > CLE_FLAT32_SEGMENT)) {
			return "unsupported PMW1 object span";
		}
	}
	return NULL;
}

static const char* read_fixups(const struct module* m, uint64_t page,
							   int64_t start, uint32_t size, struct site** site,
							   uint32_t* nsite) {
	if (page >= m->pages) {
		return table;
	}
	uint32_t from = cle_u32(m->fixup_page + 4 * page),
			 to = cle_u32(m->fixup_page + 4 * page + 4);
	if (from > to || to > m->records) {
		return table;
	}
	const uint8_t *at = m->record + from, *end = m->record + to;
	while (at < end) {
		if (end - at < 2) {
			return table;
		}
		unsigned source = at[0], flags = at[1], kind = source & ~LE_LIST,
				 count = 1;
		if ((kind != LE_OFFSET16 && kind != LE_OFFSET32 &&
			 kind != LE_RELATIVE32) ||
			(flags && flags != LE_ADDEND32)) {
			return "unsupported LE fixup";
		}
		bool list = source & LE_LIST;
		size_t head = list ? 3 : 4, width = flags ? 4 : 2;
		if ((size_t)(end - at) < head + 1 + width) {
			return table;
		}
		const uint8_t* offset = at + 2;
		struct site s = {.object = at[head],
						 .width = kind == LE_OFFSET16 ? 2 : 4,
						 .relative = kind == LE_RELATIVE32};
		s.addend = flags ? cle_u32(at + head + 1) : cle_u16(at + head + 1);
		if (!s.object || s.object > m->objects) {
			return "LE fixup names no object";
		}
		if (list) {
			count = at[2];
		}
		at += head + 1 + width;
		if (list) {
			offset = at;
			if ((size_t)(end - at) < 2 * (size_t)count) {
				return table;
			}
			at += 2 * (size_t)count;
		}
		for (unsigned i = 0; i < count; i++) {
			int value = (int16_t)cle_u16(offset + 2 * i);
			if (value <= -(int)s.width || value >= LE_PAGE) {
				return "LE fixup source does not touch its page";
			}
			s.offset = start + value;
			if (s.offset < 0 || s.offset + s.width > size) {
				return "LE fixup outside its object";
			}
			if (!grow(site, *nsite, sizeof **site)) {
				return memory;
			}
			(*site)[(*nsite)++] = s;
		}
	}
	return NULL;
}

static const char* read_object(const struct module* m, const uint8_t* object,
							   uint8_t* used, uint8_t* image,
							   struct site** site, uint32_t* nsite) {
	uint32_t size = cle_u32(object), first = cle_u32(object + 12) - 1,
			 count = cle_u32(object + 16);
	if (!count) {
		return NULL;
	}
	uint64_t zeros = 0;
	for (uint32_t i = 0; i < first; i++) {
		zeros += m->page_map[4 * (size_t)i + 3] == LE_ZERO_PAGE;
	}
	for (uint32_t j = 0; j < count; j++) {
		uint64_t page = (uint64_t)first + j;
		const uint8_t* map = m->page_map + 4 * page;
		uint32_t number =
					 (uint32_t)map[0] << 16 | (uint32_t)map[1] << 8 | map[2],
				 at = j * LE_PAGE;
		if (used[page]++) {
			return "LE objects share a page";
		}
		if (map[3] == LE_ZERO_PAGE) {
			zeros++;
			continue;
		}
		if (map[3] || !number || number > m->pages) {
			return "unsupported LE page encoding";
		}
		uint32_t length = number == m->pages ? m->last_page : LE_PAGE;
		if (length > size - at) {
			length = size - at;
		}
		if (image) {
			memcpy(image + at,
				   m->data + m->physical + (uint64_t)(number - 1) * LE_PAGE,
				   length);
		}
		const char* why = read_fixups(m, page - zeros, at, size, site, nsite);
		if (why) {
			return why;
		}
	}
	return NULL;
}

static const char* sort_sites(struct site** site, uint32_t* nsite) {
	if (!*nsite) {
		return NULL;
	}
	qsort(*site, *nsite, sizeof **site, by_offset);
	uint32_t kept = 1;
	for (uint32_t i = 1; i < *nsite; i++) {
		const struct site *a = *site + kept - 1, *b = *site + i;
		if (a->offset == b->offset) {
			if (a->object != b->object || a->addend != b->addend ||
				a->relative != b->relative || a->width != b->width) {
				return "conflicting LE fixups at a page boundary";
			}
			continue;
		}
		if (b->offset - a->offset < a->width) {
			return "overlapping LE fixups";
		}
		(*site)[kept++] = *b;
	}
	*nsite = kept;
	return NULL;
}

static const char* read_block(const struct module* m, const uint8_t* data,
							  uint32_t stored, uint8_t* out, uint32_t size) {
	if (m->packed) {
		return cle_pmw1_unpack(data, stored, out, size) ? NULL : unpack;
	}
	if (stored != size) {
		return unpack;
	}
	memcpy(out, data, size);
	return NULL;
}

static const char* read_pmw1_fixups(const struct module* m,
									const uint8_t* object, struct site** site,
									uint32_t* nsite) {
	uint32_t at = cle_u32(object + 12), size = cle_u32(object);
	uint8_t* block = malloc(0xffff);
	const char* why = block ? NULL : memory;
	for (uint32_t left = cle_u32(object + 16);
		 cle_stage(why) == CLE_RUNNING && left; left--) {
		if (!inside(at, 4, m->records) ||
			!inside((uint64_t)at + 4, cle_u16(m->record + at), m->records)) {
			why = outside;
			break;
		}
		const uint8_t* head = m->record + at;
		uint32_t stored = cle_u16(head), length = cle_u16(head + 2);
		at += 4 + stored;
		why = length % PMW1_FIXUP ? unpack
								  : read_block(m, head + 4, stored, block, length);
		for (const uint8_t* f = block;
			 cle_stage(why) == CLE_RUNNING && f < block + length;
			 f += PMW1_FIXUP) {
			struct site s = {.offset = (int32_t)cle_u32(f + 1),
							 .object = f[5],
							 .addend = cle_u32(f + 6),
							 .width = 4,
							 .relative = f[0] == LE_RELATIVE32};
			if (f[0] != LE_OFFSET32 && f[0] != LE_RELATIVE32) {
				why = "unsupported PMW1 fixup";
			} else if (!s.object || s.object > m->objects) {
				why = "PMW1 fixup names no object";
			} else if (s.offset < 0 || s.offset + 4 > size) {
				why = "PMW1 fixup outside its object";
			} else if (!grow(site, *nsite, sizeof **site)) {
				why = memory;
			} else {
				(*site)[(*nsite)++] = s;
			}
		}
	}
	free(block);
	return why;
}

static const char* read_pmw1_object(const struct module* m,
									const uint8_t* object, uint8_t* image,
									struct site** site, uint32_t* nsite) {
	uint64_t at = m->physical;
	for (const uint8_t* o = m->object; o < object; o += LE_OBJECT) {
		at += cle_u32(o + 4);
	}
	uint32_t size = cle_u32(object), stored = cle_u32(object + 4),
			 length = cle_u32(object + 20);
	if (!inside(at, stored, m->header_size)) {
		return outside;
	}
	if (image && length) {
		uint8_t* data = malloc(length);
		const char* why =
			data ? read_block(m, m->header + at, stored, data, length) : memory;
		if (cle_stage(why) == CLE_RUNNING) {
			memcpy(image, data, length < size ? length : size);
		}
		free(data);
		if (why) {
			return why;
		}
	}
	return read_pmw1_fixups(m, object, site, nsite);
}

static const char* add_entry(struct cle_segments* out, uint32_t segment,
							 uint32_t offset) {
	if (!grow(&out->entry, out->nentry, 2 * sizeof *out->entry)) {
		return memory;
	}
	out->entry[2 * (size_t)out->nentry] = segment;
	out->entry[2 * (size_t)out->nentry++ + 1] = offset;
	return NULL;
}

static const char* add_object(const struct module* m, const uint8_t* object,
							  const uint32_t* number, uint8_t* used,
							  struct cle_segments* out) {
	uint32_t size = cle_u32(object), nsite = 0;
	struct site* site = NULL;
	uint8_t* image = NULL;
	const char* why = NULL;
	bool code = is_code(object);
	uint32_t target_of[256] = {0}, targets = 0;
	if (code) {
		uint8_t* grown = size <= UINT32_MAX - out->size
							 ? realloc(out->image, (size_t)out->size + size)
							 : NULL;
		if (!grown) {
			return memory;
		}
		out->image = grown;
		image = memset(grown + out->size, 0, size);
	}
	why = m->pmw1 ? read_pmw1_object(m, object, image, &site, &nsite)
				  : read_object(m, object, used, image, &site, &nsite);
	if (cle_stage(why) == CLE_RUNNING) {
		why = sort_sites(&site, &nsite);
	}
	for (uint32_t i = 0; cle_stage(why) == CLE_RUNNING && i < nsite; i++) {
		const uint8_t* target =
			m->object + LE_OBJECT * (size_t)(site[i].object - 1);
		if (code && !grow(&out->fixup, out->nfixup, 2 * sizeof *out->fixup)) {
			why = memory;
		} else if (code) {
			uint32_t* known = &target_of[site[i].object];
			uint32_t* record = &out->fixup[2 * (size_t)out->nfixup++];
			if (!*known) {
				*known = ++targets;
			}
			record[0] = out->size + (uint32_t)site[i].offset;
			record[1] =
				CLE_SITE(site[i].width, site[i].relative, *known - 1);
			for (uint32_t b = 0; !site[i].relative && b < site[i].width; b++) {
				image[site[i].offset + b] = (uint8_t)(site[i].addend >> 8 * b);
			}
		}
		if (cle_stage(why) == CLE_FAILED || site[i].width != 4 ||
			!is_code(target) || site[i].addend >= cle_u32(target)) {
			continue;
		}
		why = add_entry(out, number[site[i].object - 1], site[i].addend);
	}
	if (code) {
		out->size += size;
	}
	free(site);
	return why;
}

static const char* add_module(const uint8_t* data, size_t at, size_t end,
							  size_t header_end, struct cle_segments* out) {
	struct module m = {.data = data,
					   .size = end,
					   .header = data + at,
					   .header_size = header_end - at};
	const char* why = m.header_size >= 4 && !memcmp(m.header, "PMW1", 4)
						  ? open_pmw1(&m)
						  : open_module(&m);
	if (why) {
		return why;
	}
	uint32_t* number = calloc((size_t)m.objects + 1, sizeof *number);
	uint8_t* used = calloc(m.logical + 1, 1);
	if (!number || !used) {
		why = memory;
	}
	for (uint32_t i = 0; cle_stage(why) == CLE_RUNNING && i < m.objects; i++) {
		const uint8_t* object = m.object + LE_OBJECT * (size_t)i;
		if (!is_code(object)) {
			continue;
		}
		if (out->nsegment == 0xffff) {
			why = "more than 65535 LE code objects";
		} else if (!grow(&out->segment, out->nsegment, sizeof *out->segment)) {
			why = memory;
		} else {
			out->segment[out->nsegment++] = cle_u32(object);
			number[i] = out->nsegment;
		}
	}
	for (uint32_t i = 0; cle_stage(why) == CLE_RUNNING && i < m.objects; i++) {
		why =
			add_object(&m, m.object + LE_OBJECT * (size_t)i, number, used, out);
	}
	if (cle_stage(why) == CLE_RUNNING && m.entry_object &&
		m.entry_object <= m.objects) {
		const uint8_t* object =
			m.object + LE_OBJECT * (size_t)(m.entry_object - 1);
		if (is_code(object) && m.entry < cle_u32(object)) {
			why = add_entry(out, number[m.entry_object - 1], m.entry);
		}
	}
	free(number);
	free(used);
	return why;
}

static bool member_name(const uint8_t* row, uint8_t name[8]) {
	unsigned length = 8;
	while (length && (row[length - 1] == ' ' || !row[length - 1])) {
		length--;
	}
	memset(name, 0, 8);
	memcpy(name, row, length);
	for (unsigned i = 0; i < length; i++) {
		if (name[i] & 0x80) {
			return false;
		}
	}
	return length;
}

static const char* add_members(const uint8_t* data, size_t size, size_t w3,
							   struct cle_segments* out) {
	if (!inside(w3, W3_HEADER, size)) {
		return table;
	}
	unsigned count = cle_u16(data + w3 + 4);
	const uint8_t* row = data + w3 + W3_HEADER;
	uint64_t first = (uint64_t)w3 + W3_HEADER + W3_MEMBER * (uint64_t)count;
	if (first > size) {
		return table;
	}
	for (unsigned i = 0; i < count; i++, row += W3_MEMBER) {
		uint64_t at = cle_u32(row + 8), header = cle_u32(row + 12);
		uint64_t end = i + 1 < count ? cle_u32(row + W3_MEMBER + 8) : size;
		uint8_t name[8], other[8];
		bool good = member_name(row, name) && at >= first && header &&
					at + header <= end;
		for (unsigned k = 1; good && k <= i; k++) {
			good = !member_name(row - W3_MEMBER * (size_t)k, other) ||
				   memcmp(name, other, 8);
		}
		if (!good) {
			return "invalid W3 member directory";
		}
		if (end > size) {
			end = size;
		}
		if (at + header > end) {
			return table;
		}
		const char* why = add_module(data, (size_t)at, (size_t)end,
									 (size_t)(at + header), out);
		if (why) {
			return why;
		}
	}
	return NULL;
}

enum chain { CHAIN_BW, CHAIN_NEXT, CHAIN_MZ };

static size_t bound_program(const uint8_t* data, size_t size) {
	if (size < MZ_HEADER || memcmp(data, "MZ", 2)) {
		return 0;
	}
	uint32_t last = cle_u16(data + 2), pages = cle_u16(data + 4);
	uint64_t bw = (uint64_t)pages * 512 - (last ? 512 - last : 0);
	uint32_t next = 0;
	for (enum chain chain = CHAIN_BW;;) {
		switch (chain) {
			case CHAIN_BW:
				if (!inside(bw, BW_NEXT + 4, size) ||
					memcmp(data + bw, "BW", 2)) {
					return 0;
				}
				next = cle_u32(data + bw + BW_NEXT);
				if (next <= bw || !inside(next, MZ_HEADER, size)) {
					return 0;
				}
				chain = memcmp(data + next, "MZ", 2) ? CHAIN_NEXT : CHAIN_MZ;
				break;
			case CHAIN_NEXT:
				bw = next;
				chain = CHAIN_BW;
				break;
			case CHAIN_MZ:
				return next;
		}
	}
}

int cle_le(const uint8_t* data, size_t size, struct cle_segments* out,
		   char error[CLE_ERROR]) {
	struct cle_segments s = {.layout = CLE_LAYOUT_FLAT32};
	size_t bound = bound_program(data, size);
	data += bound;
	size -= bound;
	size_t at = size >= 64 && !memcmp(data, "MZ", 2) ? cle_u32(data + 60) : 0,
		   causeway = cle_causeway_at(data, size);
	const char* why = NULL;
	if (causeway) {
		why = cle_causeway(data, size, causeway, &s);
	} else if (!inside(at, 2, size)) {
		why = "expected an Intel LE module";
	} else if (!memcmp(data + at, "W3", 2)) {
		why = add_members(data, size, at, &s);
	} else {
		why = add_module(data, at, size, size, &s);
	}
	if (cle_stage(why) == CLE_RUNNING && !s.nsegment) {
		why = "LE program has no 32-bit code object";
	}
	if (cle_stage(why) == CLE_RUNNING && !s.nentry) {
		why = "LE program has no entry in a 32-bit code object";
	}
	if (cle_stage(why) == CLE_FAILED) {
		cle_segments_free(&s);
		snprintf(error, CLE_ERROR, "%s", why);
		return 1;
	}
	qsort(s.entry, s.nentry, 2 * sizeof *s.entry, by_entry);
	uint32_t kept = 1;
	for (uint32_t i = 1; i < s.nentry; i++) {
		if (by_entry(s.entry + 2 * (size_t)i,
					 s.entry + 2 * (size_t)(kept - 1))) {
			memmove(s.entry + 2 * (size_t)kept++, s.entry + 2 * (size_t)i,
					2 * sizeof *s.entry);
		}
	}
	s.nentry = kept;
	*out = s;
	return 0;
}
