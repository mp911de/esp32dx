#include <stdbool.h>

#include "internal.h"

enum { MZ_HEADER = 28, P3_HEADER = 64, P3_SEGMENT = 8, CWC_HEADER = 12 };
enum {
	P3_PAGES = 1 << 20,
	P3_CLASS = 15 << 21,
	P3_CODE32 = 1 << 26,
	P3_FLAT = 1 << 27,
	P3_ADDRESS = 0xfffffff
};
enum { CWC_END, CWC_REFILL, CWC_REBASE, CWC_LITERAL, CWC_CODES = 16 };

static const char memory[] = "out of memory",
				  table[] = "CauseWay table outside the file",
				  packed[] = "invalid CauseWay compressed data";

struct file {
	const uint8_t* data;
	size_t size, at;
	bool compressed;
};

struct output {
	uint8_t* data;
	uint32_t size, at;
};

static uint32_t read_bytes(struct cle_stream* s, unsigned bytes) {
	uint32_t value = 0;
	for (unsigned i = 0; i < bytes; i++) {
		value |= (uint32_t)cle_byte(s) << 8 * i;
	}
	return value;
}

static void refill(struct cle_stream* s) {
	cle_load(s, s->size - s->at < 4 ? 0 : read_bytes(s, 4), 32);
}

static unsigned bit(struct cle_stream* s) {
	unsigned value = cle_high_bit(s, 32);
	if (s->state == CLE_REFILL) {
		refill(s);
	}
	return value;
}

static bool copy(struct output* out, uint32_t distance, uint32_t length) {
	if (length > out->size - out->at || distance > out->at) {
		return false;
	}
	for (; length--; out->at++) {
		out->data[out->at] = out->data[out->at - distance];
	}
	return true;
}

static bool fill(struct output* out, uint32_t value, uint32_t length) {
	if (length > out->size - out->at) {
		return false;
	}
	memset(out->data + out->at, (int)value, length);
	out->at += length;
	return true;
}

static enum cle_token next_token(struct cle_stream* s, unsigned width,
								 uint32_t* length, uint32_t* position) {
	if (bit(s)) {
		return CLE_LITERAL;
	}
	if (bit(s)) {
		*length = bit(s) << 1;
		*length |= bit(s);
		*position = read_bytes(s, 1);
		return CLE_MATCH;
	}
	if (bit(s)) {
		uint32_t code = read_bytes(s, 2);
		*length = code & 15;
		*position = code >> 4;
		return CLE_MATCH;
	}
	uint32_t code = read_bytes(s, 3);
	*length = code & ((1u << width) - 1);
	*position = code >> width;
	if (*position || *length >= CWC_CODES) {
		return CLE_MATCH;
	}
	return *length == CWC_END ? CLE_END : CLE_CONTROL;
}

static bool unpack(struct cle_stream* s, unsigned width, struct output* out) {
	refill(s);
	while (!cle_truncated(s)) {
		uint32_t length = 0, position = 0;
		switch (next_token(s, width, &length, &position)) {
			case CLE_LITERAL:
				if (!fill(out, read_bytes(s, 1), 1)) {
					return false;
				}
				break;
			case CLE_MATCH:
				if (position ? !copy(out, position + length + 1, length + 2)
							 : !fill(out, read_bytes(s, 1), length + 3)) {
					return false;
				}
				break;
			case CLE_CONTROL:
				if (length > CWC_LITERAL) {
					return false;
				}
				for (uint32_t n = length == CWC_LITERAL ? read_bytes(s, 1) : 0;
					 n; n--) {
					if (!fill(out, read_bytes(s, 1), 1)) {
						return false;
					}
				}
				break;
			case CLE_END:
				return !cle_truncated(s) && out->at == out->size;
		}
	}
	return false;
}

static const char* read_block(struct file* f, uint64_t size, uint8_t** out) {
	const uint8_t* at = f->data + f->at;
	size_t left = f->size - f->at;
	if (size > UINT32_MAX || (!f->compressed && size > left)) {
		return table;
	}
	if (!(*out = calloc(size ? size : 1, 1))) {
		return memory;
	}
	if (!size) {
		return NULL;
	}
	if (!f->compressed) {
		memcpy(*out, at, size);
		f->at += size;
		return NULL;
	}
	if (left < CWC_HEADER || cle_u32(at + 8) > left - CWC_HEADER) {
		return table;
	}
	struct cle_stream s = {.data = at + CWC_HEADER, .size = cle_u32(at + 8)};
	struct output o = {.data = *out, .size = (uint32_t)size};
	if (memcmp(at, "CWC", 3) || at[3] < 8 || at[3] > 16 ||
		cle_u32(at + 4) != size || !unpack(&s, at[3], &o)) {
		return packed;
	}
	f->at += CWC_HEADER + s.size;
	return NULL;
}

static int ascending(const void* a, const void* b) {
	uint32_t x = *(const uint32_t*)a & P3_ADDRESS,
			 y = *(const uint32_t*)b & P3_ADDRESS;
	return (x > y) - (x < y);
}

static uint32_t span(const uint8_t* segment) {
	uint32_t flags = cle_u32(segment + 4), size = flags & (P3_PAGES - 1);
	return flags & P3_PAGES ? size << 12 : size;
}

static bool is_code(const uint8_t* segment) {
	uint32_t flags = cle_u32(segment + 4);
	return flags & P3_FLAT && flags & P3_CODE32 && !(flags & P3_CLASS);
}

static const char* add_code(const uint8_t* image, uint32_t length,
							const uint8_t* segment, const uint32_t* reloc,
							uint32_t nreloc, struct cle_segments* out) {
	uint32_t base = cle_u32(segment), size = span(segment), targets = 0,
			 own_target = 0, image_target = 0;
	if (!size || size > CLE_FLAT32_SEGMENT || size > UINT32_MAX - out->size) {
		return "unsupported CauseWay segment span";
	}
	uint8_t* grown = realloc(out->image, (size_t)out->size + size);
	if (!grown) {
		return memory;
	}
	out->image = grown;
	memset(grown + out->size, 0, size);
	if (base < length) {
		memcpy(grown + out->size, image + base,
			   size < length - base ? size : length - base);
	}
	for (uint32_t i = 0; i < nreloc; i++) {
		uint32_t at = reloc[i] & P3_ADDRESS, width = reloc[i] >> 28 ? 4 : 2;
		if (at < base || at - base >= size) {
			continue;
		}
		if (width > size - (at - base)) {
			return "CauseWay fixup outside its segment";
		}
		uint8_t* place = grown + out->size + (at - base);
		uint32_t value = width == 4 ? cle_u32(place) : 0;
		bool own = width == 4 && value >= base && value - base < size;
		uint32_t* known = own ? &own_target : &image_target;
		uint32_t* record = &out->fixup[2 * (size_t)out->nfixup++];
		if (!*known) {
			*known = ++targets;
		}
		for (uint32_t b = 0; own && b < width; b++) {
			place[b] = (uint8_t)((value - base) >> 8 * b);
		}
		record[0] = out->size + at - base;
		record[1] = CLE_SITE(width, false, *known - 1);
	}
	out->segment[out->nsegment++] = size;
	out->size += size;
	return NULL;
}

static void add_entry(const uint8_t* segment, uint32_t count, uint32_t address,
					  struct cle_segments* out) {
	uint32_t number = 0;
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t* s = segment + P3_SEGMENT * (size_t)i;
		number += is_code(s);
		if (is_code(s) && address >= cle_u32(s) &&
			address - cle_u32(s) < span(s)) {
			out->entry[2 * (size_t)out->nentry] = number;
			out->entry[2 * (size_t)out->nentry++ + 1] = address - cle_u32(s);
			return;
		}
	}
}

static const char* add_program(const uint8_t* header, const uint8_t* segment,
							   uint32_t* reloc, const uint8_t* image,
							   struct cle_segments* out) {
	uint32_t length = cle_u32(header + 6), nreloc = cle_u32(header + 16),
			 count = cle_u16(header + 14), start = cle_u16(header + 24);
	out->segment = calloc((size_t)count + 1, sizeof *out->segment);
	out->fixup = calloc((size_t)nreloc + 1, 2 * sizeof *out->fixup);
	out->entry = calloc((size_t)nreloc + 1, 2 * sizeof *out->entry);
	if (!out->segment || !out->fixup || !out->entry) {
		return memory;
	}
	qsort(reloc, nreloc, sizeof *reloc, ascending);
	for (uint32_t i = 0, end = 0; i < nreloc; i++) {
		uint32_t at = reloc[i] & P3_ADDRESS, kind = reloc[i] >> 28,
				 width = kind ? 4 : 2;
		if (kind > 1) {
			return "unsupported CauseWay fixup";
		}
		if (at < end || at > length || width > length - at) {
			return "CauseWay fixups overlap or lie outside the image";
		}
		end = at + width;
	}
	uint64_t end = 0;
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t* s = segment + P3_SEGMENT * (size_t)i;
		if (!is_code(s)) {
			continue;
		}
		if (cle_u32(s) < end) {
			return "CauseWay code segments overlap or are out of order";
		}
		end = (uint64_t)cle_u32(s) + span(s);
		const char* why = add_code(image, length, s, reloc, nreloc, out);
		if (why) {
			return why;
		}
	}
	if (!out->nsegment) {
		return "CauseWay program has no flat 32-bit code segment";
	}
	if (start < count && is_code(segment + P3_SEGMENT * (size_t)start)) {
		add_entry(segment, count,
				  cle_u32(segment + P3_SEGMENT * (size_t)start) +
					  cle_u32(header + 20),
				  out);
	}
	for (uint32_t i = 0; i < nreloc; i++) {
		if (reloc[i] >> 28) {
			add_entry(segment, count,
					  cle_u32(image + (reloc[i] & P3_ADDRESS)), out);
		}
	}
	return NULL;
}

size_t cle_causeway_at(const uint8_t* data, size_t size) {
	if (size < MZ_HEADER || memcmp(data, "MZ", 2)) {
		return 0;
	}
	size_t last = cle_u16(data + 2),
		   end = cle_u16(data + 4) * (size_t)512 - (last ? 512 - last : 0);
	return end >= MZ_HEADER && end <= size && size - end >= P3_HEADER &&
				   !memcmp(data + end, "3P", 2)
			   ? end
			   : 0;
}

const char* cle_causeway(const uint8_t* data, size_t size, size_t at,
						 struct cle_segments* out) {
	const uint8_t* header = data + at;
	struct file f = {.data = data,
					 .size = size,
					 .at = at + P3_HEADER,
					 .compressed = cle_u32(header + 32) >> 31};
	const uint64_t sizes[] = {cle_u16(header + 14) * (uint64_t)P3_SEGMENT,
							  cle_u32(header + 16) * (uint64_t)4,
							  cle_u32(header + 42), cle_u32(header + 46),
							  cle_u32(header + 6)};
	uint8_t* block[5] = {0};
	const char* why =
		cle_u32(header + 50) ? "CauseWay program imports from a DLL" : NULL;
	for (int i = 0; cle_stage(why) == CLE_RUNNING && i < 5; i++) {
		why = read_block(&f, sizes[i], &block[i]);
	}
	if (cle_stage(why) == CLE_RUNNING) {
		why = add_program(header, block[0], (uint32_t*)block[1], block[4], out);
	}
	for (int i = 0; i < 5; i++) {
		free(block[i]);
	}
	return why;
}
