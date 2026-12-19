#define _POSIX_C_SOURCE 200809L

#include "fat-volume.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shortname.h"

enum {
	SECTOR = 512,
	ENTRY = 32,
	KEY = SHORTNAME_BASE + SHORTNAME_EXTENSION,
	CHUNK = 4096,
	WINDOW = 512,
	FAT12_CLUSTERS = 4085,
	FAT16_CLUSTERS = 65525,
	ATTRIBUTE_VOLUME = 0x08,
	ATTRIBUTE_LONG_NAME = 0x0F,
	DELETED = 0xE5,
	KANJI_E5 = 0x05,
	PATH_LENGTH = 512,
};

#define FAIL(v, ...)                                                 \
	(((v)->error_size > 0                                            \
		  ? (void)snprintf((v)->error, (v)->error_size, __VA_ARGS__) \
		  : (void)0),                                                \
	 -1)

struct diskview {
	diskview_read_at read_at;
	diskview_write_at write_at;
	void* context;
	uint64_t fat;
	uint64_t root;
	uint64_t data;
	uint32_t fat_bytes;
	uint32_t root_entries;
	uint32_t cluster_bytes;
	uint32_t clusters;
	uint32_t hint;
	uint8_t fats;
	uint8_t bits;
	char* error;
	size_t error_size;
	uint64_t window_at;
	uint32_t window_length;
	uint8_t window[WINDOW];
	uint8_t sector[SECTOR];
	uint8_t chunk[CHUNK];
};

typedef struct {
	uint64_t offset;
	uint8_t raw[ENTRY];
} slot;

typedef diskview_chain chain;

typedef struct {
	bool root;
	bool folder;
	uint32_t first;
	uint32_t parent;
	slot entry;
} found;

static const uint16_t CP850[128] = {
	0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA,
	0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5, 0x00C9, 0x00E6,
	0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC,
	0x00F8, 0x00A3, 0x00D8, 0x00D7, 0x0192, 0x00E1, 0x00ED, 0x00F3, 0x00FA,
	0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x00AE, 0x00AC, 0x00BD, 0x00BC,
	0x00A1, 0x00AB, 0x00BB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00C1,
	0x00C2, 0x00C0, 0x00A9, 0x2563, 0x2551, 0x2557, 0x255D, 0x00A2, 0x00A5,
	0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x00E3, 0x00C3,
	0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x00A4, 0x00F0,
	0x00D0, 0x00CA, 0x00CB, 0x00C8, 0x0131, 0x00CD, 0x00CE, 0x00CF, 0x2518,
	0x250C, 0x2588, 0x2584, 0x00A6, 0x00CC, 0x2580, 0x00D3, 0x00DF, 0x00D4,
	0x00D2, 0x00F5, 0x00D5, 0x00B5, 0x00FE, 0x00DE, 0x00DA, 0x00DB, 0x00D9,
	0x00FD, 0x00DD, 0x00AF, 0x00B4, 0x00AD, 0x00B1, 0x2017, 0x00BE, 0x00B6,
	0x00A7, 0x00F7, 0x00B8, 0x00B0, 0x00A8, 0x00B7, 0x00B9, 0x00B3, 0x00B2,
	0x25A0, 0x00A0,
};

static uint16_t le16(const uint8_t* p) {
	return (uint16_t)(p[0] | (uint16_t)(p[1] << 8));
}

static uint32_t le32(const uint8_t* p) {
	return (uint32_t)le16(p) | ((uint32_t)le16(p + 2) << 16);
}

static void put16(uint8_t* p, uint32_t value) {
	p[0] = (uint8_t)(value & 0xFFU);
	p[1] = (uint8_t)((value >> 8) & 0xFFU);
}

static void put32(uint8_t* p, uint32_t value) {
	put16(p, value & 0xFFFFU);
	put16(p + 2, value >> 16);
}

static int read_bytes(diskview* v, uint64_t offset, void* buffer,
					  size_t length) {
	if (v->read_at(v->context, offset, buffer, length) != 0) {
		return FAIL(v, "The Disk image cannot be read at byte %llu.",
					(unsigned long long)offset);
	}
	return 0;
}

static int write_bytes(diskview* v, uint64_t offset, const void* buffer,
					   size_t length) {
	if (v->write_at(v->context, offset, buffer, length) != 0) {
		return FAIL(v, "The Disk image cannot be written at byte %llu.",
					(unsigned long long)offset);
	}
	return 0;
}

static bool valid_cluster(const diskview* v, uint32_t cluster) {
	return cluster >= 2 && cluster < v->clusters + 2;
}

static uint32_t end_of_chain(const diskview* v) {
	return v->bits == 12 ? 0xFF8U : 0xFFF8U;
}

static uint64_t cluster_offset(const diskview* v, uint32_t cluster) {
	return v->data + (uint64_t)(cluster - 2) * v->cluster_bytes;
}

static uint32_t fat_offset(const diskview* v, uint32_t cluster) {
	return v->bits == 16 ? cluster * 2 : cluster + cluster / 2;
}

static int fat_get(diskview* v, uint32_t cluster, uint32_t* value) {
	const uint32_t at = fat_offset(v, cluster);
	if (v->window_length == 0 || at < v->window_at ||
		at + 2 > v->window_at + v->window_length) {
		uint32_t start = at - at % WINDOW;
		if (start + WINDOW < at + 2) {
			start = at;
		}
		const uint32_t length =
			v->fat_bytes - start < WINDOW ? v->fat_bytes - start : WINDOW;
		v->window_length = 0;
		if (read_bytes(v, v->fat + start, v->window, length) != 0) {
			return -1;
		}
		v->window_at = start;
		v->window_length = length;
	}
	const uint32_t pair = le16(v->window + (at - v->window_at));
	*value = v->bits == 16 ? pair : (cluster & 1U) ? pair >> 4 : pair & 0xFFFU;
	return 0;
}

static int fat_set(diskview* v, uint32_t entry, uint32_t value) {
	const uint32_t at = fat_offset(v, entry);
	for (uint32_t copy = 0; copy < v->fats; copy++) {
		const uint64_t offset = v->fat + (uint64_t)copy * v->fat_bytes + at;
		uint8_t pair[2];
		uint32_t merged = value;
		if (v->bits == 12) {
			if (read_bytes(v, offset, pair, sizeof pair) != 0) {
				return -1;
			}
			merged = entry & 1U ? (le16(pair) & 0x000FU) | (value << 4)
								: (le16(pair) & 0xF000U) | value;
		}
		put16(pair, merged);
		if (write_bytes(v, offset, pair, sizeof pair) != 0) {
			return -1;
		}
		for (uint32_t i = 0; copy == 0 && i < 2; i++) {
			if (at + i >= v->window_at &&
				at + i < v->window_at + v->window_length) {
				v->window[at + i - v->window_at] = pair[i];
			}
		}
	}
	return 0;
}

static void chain_start(chain* c, uint32_t first) {
	c->cluster = first;
	c->mark = first;
	c->steps = 0;
	c->limit = 2;
}

static int chain_next(diskview* v, chain* c, const char* path_label) {
	uint32_t next = 0;
	if (fat_get(v, c->cluster, &next) != 0) {
		return -1;
	}
	if (next >= end_of_chain(v)) {
		return 0;
	}
	if (!valid_cluster(v, next)) {
		return FAIL(v, "%s has a broken cluster chain.", path_label);
	}
	if (next == c->mark) {
		return FAIL(v, "%s has a cluster chain that runs in a loop.",
					path_label);
	}
	c->steps++;
	if (c->steps == c->limit) {
		c->mark = next;
		c->limit *= 2;
		c->steps = 0;
	}
	c->cluster = next;
	return 1;
}

static bool dos_character(unsigned char c) {
	return c >= 0x80U || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		   (c != '\0' && strchr("!#$%&'()-@^_`{}~", c) != NULL);
}

static const shortname_medium FAT = {dos_character, true};

static uint32_t decode(const char** cursor, const char* end) {
	const unsigned char* p = (const unsigned char*)*cursor;
	const unsigned char lead = *p++;
	int extra = lead < 0x80U   ? 0
				: lead < 0xC0U ? -1
				: lead < 0xE0U ? 1
				: lead < 0xF0U ? 2
				: lead < 0xF8U ? 3
							   : -1;
	uint32_t code = extra == 0   ? lead
					: extra == 1 ? lead & 0x1FU
					: extra == 2 ? lead & 0x0FU
								 : lead & 0x07U;
	for (; extra > 0; extra--) {
		if ((const char*)p >= end || (*p & 0xC0U) != 0x80U) {
			extra = -1;
			break;
		}
		code = (code << 6) | (*p++ & 0x3FU);
	}
	*cursor = (const char*)p;
	return extra < 0 ? 0xFFFDU : code;
}

static uint32_t upper(uint32_t code) {
	if ((code >= 'a' && code <= 'z') ||
		(code >= 0xE0U && code <= 0xFEU && code != 0xF7U)) {
		return code - 0x20U;
	}
	return code;
}

static size_t dos_name(const char* name, size_t length, char* to) {
	size_t written = 0;
	for (const char* cursor = name; cursor < name + length;) {
		const uint32_t code = upper(decode(&cursor, name + length));
		char byte = '?';
		if (code < 0x80U) {
			byte = (char)code;
		}
		for (unsigned i = 0; code >= 0x80U && i < 128; i++) {
			if (CP850[i] == code) {
				byte = (char)(0x80U + i);
				break;
			}
		}
		to[written++] = byte;
	}
	return written;
}

static size_t utf8(uint32_t code, char* to) {
	if (code < 0x80U) {
		to[0] = (char)code;
		return 1;
	}
	if (code < 0x800U) {
		to[0] = (char)(0xC0U | (code >> 6));
		to[1] = (char)(0x80U | (code & 0x3FU));
		return 2;
	}
	to[0] = (char)(0xE0U | (code >> 12));
	to[1] = (char)(0x80U | ((code >> 6) & 0x3FU));
	to[2] = (char)(0x80U | (code & 0x3FU));
	return 3;
}

static void shown_name(const uint8_t* raw, char* to) {
	size_t written = 0;
	for (int part = 0; part < 2; part++) {
		const int from = part == 0 ? 0 : SHORTNAME_BASE;
		int to_index = part == 0 ? SHORTNAME_BASE : KEY;
		while (to_index > from && raw[to_index - 1] == ' ') {
			to_index--;
		}
		if (part == 1 && to_index > from) {
			to[written++] = '.';
		}
		for (int i = from; i < to_index; i++) {
			const uint8_t byte =
				i == 0 && raw[0] == KANJI_E5 ? DELETED : raw[i];
			const uint32_t code = byte >= 0x80U ? CP850[byte - 0x80U]
								  : byte < 0x20U || byte == 0x7FU ? 0xFFFDU
																  : byte;
			written += utf8(code, to + written);
		}
	}
	to[written] = '\0';
}

static void key_of(const shortname* name, uint8_t* key) {
	memset(key, ' ', KEY);
	for (size_t i = 0; name->base[i] != '\0'; i++) {
		key[i] = (uint8_t)name->base[i];
	}
	for (size_t i = 0; name->extension[i] != '\0'; i++) {
		key[SHORTNAME_BASE + i] = (uint8_t)name->extension[i];
	}
	if (key[0] == DELETED) {
		key[0] = KANJI_E5;
	}
}

static bool entry_active(const uint8_t* raw) {
	return raw[0] != 0 && raw[0] != DELETED && raw[11] != ATTRIBUTE_LONG_NAME &&
		   !(raw[11] & ATTRIBUTE_VOLUME);
}

typedef int (*visitor)(diskview* v, const slot* s, void* context);

static int scan_region(diskview* v, uint64_t offset, uint32_t bytes,
					   visitor visit, void* context, bool* ended) {
	for (uint32_t done = 0; done < bytes; done += SECTOR) {
		if (read_bytes(v, offset + done, v->sector, SECTOR) != 0) {
			return -1;
		}
		for (uint32_t i = 0; i < SECTOR && done + i < bytes; i += ENTRY) {
			slot s;
			s.offset = offset + done + i;
			memcpy(s.raw, v->sector + i, ENTRY);
			const int result = visit(v, &s, context);
			if (result != 0) {
				return result;
			}
			if (s.raw[0] == 0) {
				*ended = true;
				return 0;
			}
		}
	}
	return 0;
}

static int scan_directory(diskview* v, uint32_t first, const char* path_label,
						  visitor visit, void* context, uint32_t* last) {
	bool ended = false;
	if (first == 0) {
		return scan_region(v, v->root, v->root_entries * ENTRY, visit, context,
						   &ended);
	}
	chain c;
	chain_start(&c, first);
	for (;;) {
		const int result =
			scan_region(v, cluster_offset(v, c.cluster), v->cluster_bytes,
						visit, context, &ended);
		if (result != 0 || ended) {
			return result;
		}
		const int step = chain_next(v, &c, path_label);
		if (step <= 0) {
			if (last != NULL) {
				*last = c.cluster;
			}
			return step;
		}
	}
}

typedef struct {
	const uint8_t* key;
	slot match;
} lookup;

static int find_key(diskview* v, const slot* s, void* context) {
	(void)v;
	lookup* l = context;
	if (entry_active(s->raw) && memcmp(s->raw, l->key, KEY) == 0) {
		l->match = *s;
		return 1;
	}
	return 0;
}

static const char* separator(const char* from, const char* end) {
	for (const char* p = from; p < end; p++) {
		if (*p == '/' || *p == '\\') {
			return p;
		}
	}
	return end;
}

static int resolve_path(diskview* v, const char* path, size_t length,
						found* f) {
	memset(f, 0, sizeof *f);
	f->root = true;
	f->folder = true;
	const char* end = path + length;
	for (const char* element = path; element < end;) {
		const char* stop = separator(element, end);
		const size_t element_length = (size_t)(stop - element);
		const int shown_length = (int)(stop - path);
		if (element_length == 0) {
			element = stop + 1;
			continue;
		}
		if (!f->folder) {
			return FAIL(v, "%.*s is not a folder.", (int)(element - 1 - path),
						path);
		}
		char name[PATH_LENGTH];
		shortname exact;
		if (element_length > sizeof name ||
			!shortname_exact(&FAT, name,
							 dos_name(element, element_length, name), false,
							 &exact)) {
			return FAIL(v, "%.*s does not exist.", shown_length, path);
		}
		uint8_t key[KEY];
		key_of(&exact, key);
		lookup l = {key, {0, {0}}};
		const int result =
			scan_directory(v, f->first, path, find_key, &l, NULL);
		if (result < 0) {
			return -1;
		}
		if (result == 0) {
			return FAIL(v, "%.*s does not exist.", shown_length, path);
		}
		f->root = false;
		f->parent = f->first;
		f->entry = l.match;
		f->folder = (l.match.raw[11] & DISKVIEW_FOLDER) != 0;
		f->first = le16(l.match.raw + 26);
		if (f->folder && !valid_cluster(v, f->first)) {
			return FAIL(v, "The folder %.*s is damaged.", shown_length, path);
		}
		element = stop < end ? stop + 1 : stop;
	}
	return 0;
}

static void begin_operation(diskview* v, char* error, size_t error_size) {
	v->error = error;
	v->error_size = error != NULL ? error_size : 0;
	if (v->error_size > 0) {
		error[0] = '\0';
	}
	v->window_length = 0;
}

static int require_writable(diskview* v) {
	if (v->write_at == NULL) {
		return FAIL(v, "The Disk image is open for reading only.");
	}
	return 0;
}

typedef struct {
	diskview* view;
	uint32_t folder;
	const char* path_label;
	bool failed;
	slot match;
} siblings;

static bool short_name_in_use(void* context, const shortname* candidate) {
	siblings* s = context;
	uint8_t key[KEY];
	key_of(candidate, key);
	lookup l = {key, {0, {0}}};
	const int result =
		scan_directory(s->view, s->folder, s->path_label, find_key, &l, NULL);
	s->failed |= result < 0;
	s->match = l.match;
	return result > 0;
}

static int new_key(diskview* v, const char* path, const char* name,
				   size_t length, uint32_t folder, bool is_folder, uint8_t* key,
				   slot* existing) {
	if (length == 0) {
		return FAIL(v, "Give a name.");
	}
	char bytes[PATH_LENGTH];
	if (length > sizeof bytes) {
		return FAIL(v, "The name %.*s is too long.", (int)length, name);
	}
	const size_t converted = dos_name(name, length, bytes);
	siblings s = {v, folder, path, false, {0, {0}}};
	shortname result;
	if (shortname_exact(&FAT, bytes, converted, is_folder, &result)) {
		if (short_name_in_use(&s, &result)) {
			if (existing != NULL) {
				*existing = s.match;
				key_of(&result, key);
				return 1;
			}
			return FAIL(v, "%.*s exists already.", (int)length, name);
		}
	} else if (!shortname_mapped(&FAT, bytes, converted, is_folder,
								 short_name_in_use, &s, &result)) {
		return s.failed ? -1
						: FAIL(v, "Too many names in this folder map to %s.",
							   result.base);
	}
	if (s.failed) {
		return -1;
	}
	key_of(&result, key);
	return 0;
}

static int free_slot(diskview* v, const slot* s, void* context) {
	(void)v;
	slot* out = context;
	if (s->raw[0] == 0 || s->raw[0] == DELETED) {
		*out = *s;
		return 1;
	}
	return 0;
}

static int zero_cluster(diskview* v, uint32_t cluster) {
	memset(v->chunk, 0, CHUNK);
	for (uint32_t done = 0; done < v->cluster_bytes; done += CHUNK) {
		const uint32_t n =
			v->cluster_bytes - done < CHUNK ? v->cluster_bytes - done : CHUNK;
		if (write_bytes(v, cluster_offset(v, cluster) + done, v->chunk, n) !=
			0) {
			return -1;
		}
	}
	return 0;
}

static int allocate_cluster(diskview* v, uint32_t previous, uint32_t* out) {
	for (uint32_t i = 0; i < v->clusters; i++) {
		const uint32_t cluster = 2 + (v->hint - 2 + i) % v->clusters;
		uint32_t value = 0;
		if (fat_get(v, cluster, &value) != 0) {
			return -1;
		}
		if (value == 0) {
			if (fat_set(v, cluster, 0xFFFFU & (end_of_chain(v) | 7U)) != 0 ||
				(previous != 0 && fat_set(v, previous, cluster) != 0)) {
				return -1;
			}
			v->hint = cluster + 1 < v->clusters + 2 ? cluster + 1 : 2;
			*out = cluster;
			return 0;
		}
	}
	return FAIL(v, "The disk is full.");
}

static int check_cluster_chain(diskview* v, uint32_t first,
							   const char* path_label) {
	chain c;
	chain_start(&c, first);
	int step = valid_cluster(v, first) ? 1 : 0;
	while (step > 0) {
		step = chain_next(v, &c, path_label);
	}
	return step;
}

static int free_cluster_chain(diskview* v, uint32_t first,
							  const char* path_label) {
	if (!valid_cluster(v, first)) {
		return 0;
	}
	if (check_cluster_chain(v, first, path_label) != 0) {
		return -1;
	}
	chain c;
	chain_start(&c, first);
	for (int step = 1; step > 0;) {
		const uint32_t cluster = c.cluster;
		step = chain_next(v, &c, path_label);
		if (step < 0 || fat_set(v, cluster, 0) != 0) {
			return -1;
		}
	}
	if (first < v->hint) {
		v->hint = first;
	}
	return 0;
}

static int allocate_directory_slot(diskview* v, uint32_t folder,
								   const char* path_label, slot* out) {
	uint32_t last = 0;
	const int result =
		scan_directory(v, folder, path_label, free_slot, out, &last);
	if (result != 0) {
		return result < 0 ? -1 : 0;
	}
	if (folder == 0) {
		return FAIL(v, "The root folder is full. It holds %u entries.",
					(unsigned)v->root_entries);
	}
	uint32_t cluster = 0;
	if (allocate_cluster(v, last, &cluster) != 0 ||
		zero_cluster(v, cluster) != 0) {
		return -1;
	}
	out->offset = cluster_offset(v, cluster);
	memset(out->raw, 0, ENTRY);
	return 0;
}

static void stamp(uint8_t* raw, time_t when) {
	struct tm t;
	memset(&t, 0, sizeof t);
	if (gmtime_r(&when, &t) == NULL || t.tm_year < 80) {
		t.tm_year = 80;
		t.tm_mon = 0;
		t.tm_mday = 1;
		t.tm_hour = t.tm_min = t.tm_sec = 0;
	}
	if (t.tm_year > 207) {
		t.tm_year = 207;
	}
	put16(raw + 22, (uint32_t)(t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec / 2));
	put16(raw + 24,
		  (uint32_t)((t.tm_year - 80) << 9 | (t.tm_mon + 1) << 5 | t.tm_mday));
}

static void make_entry(uint8_t* raw, const uint8_t* key, uint8_t attributes,
					   time_t when, uint32_t first, uint32_t size) {
	memset(raw, 0, ENTRY);
	memcpy(raw, key, KEY);
	raw[11] = attributes;
	stamp(raw, when);
	put16(raw + 26, first);
	put32(raw + 28, size);
}

static void report_name(const uint8_t* key, char* stored) {
	if (stored != NULL) {
		shown_name(key, stored);
	}
}

static const char* last_element(const char* path, size_t* parent_length,
								size_t* name_length) {
	size_t length = strlen(path);
	while (length > 0 &&
		   (path[length - 1] == '/' || path[length - 1] == '\\')) {
		length--;
	}
	size_t i = length;
	while (i > 0 && path[i - 1] != '/' && path[i - 1] != '\\') {
		i--;
	}
	*parent_length = i;
	*name_length = length - i;
	return path + i;
}

static int parent_folder(diskview* v, const char* path, found* parent,
						 const char** name, size_t* length) {
	size_t parent_length = 0;
	*name = last_element(path, &parent_length, length);
	if (resolve_path(v, path, parent_length, parent) != 0) {
		return -1;
	}
	if (!parent->folder) {
		return FAIL(v, "%.*s is not a folder.", (int)parent_length, path);
	}
	return 0;
}

static const char FAT32[] = "The disk uses FAT32.";
static const char DAMAGED[] =
	"The boot sector of the DOS partition is damaged.";

static int locate_dos_partition(diskview* v, uint64_t size, uint64_t* base,
								uint64_t* length) {
	if (size < SECTOR) {
		return FAIL(v, "The Disk image is too small to hold a disk.");
	}
	if (read_bytes(v, 0, v->sector, SECTOR) != 0) {
		return -1;
	}
	const uint8_t* b = v->sector;
	const bool boot_sector = (b[0] == 0xEB && b[2] == 0x90) || b[0] == 0xE9;
	*base = 0;
	*length = UINT32_MAX;
	if (boot_sector && le16(b + 11) == SECTOR) {
		return 0;
	}
	bool fat32 = false;
	bool extended = false;
	const bool table = b[510] == 0x55 && b[511] == 0xAA;
	for (size_t i = 0; table && i < 4; i++) {
		const uint8_t* p = b + 446 + i * 16;
		const uint8_t type = p[4];
		if (type == 0x01 || type == 0x04 || type == 0x06 || type == 0x0E) {
			*base = (uint64_t)le32(p + 8) * SECTOR;
			*length = le32(p + 12);
			return 0;
		}
		fat32 |= type == 0x0B || type == 0x0C;
		extended |= type == 0x05 || type == 0x0F;
	}
	if (boot_sector) {
		return FAIL(v, "%s", DAMAGED);
	}
	if (fat32) {
		return FAIL(v, "%s", FAT32);
	}
	if (extended) {
		return FAIL(v, "The disk holds only an extended DOS partition.");
	}
	if (table) {
		return FAIL(v, "The disk has no DOS partition.");
	}
	bool blank = true;
	for (int i = 0; i < SECTOR; i++) {
		blank &= b[i] == 0;
	}
	return blank ? FAIL(v, "The Disk image is blank.")
				 : FAIL(v,
						"The Disk image has neither a partition table nor a "
						"DOS boot sector.");
}

static int parse_volume_layout(diskview* v, uint64_t size, uint64_t base,
							   uint64_t length) {
	if (base > 0 && read_bytes(v, base, v->sector, SECTOR) != 0) {
		return -1;
	}
	const uint8_t* b = v->sector;
	const uint32_t per_cluster = b[13];
	const uint32_t reserved = le16(b + 14);
	const uint32_t fat_sectors = le16(b + 22);
	const uint32_t total = le16(b + 19) != 0 ? le16(b + 19) : le32(b + 32);
	v->fats = b[16];
	v->root_entries = le16(b + 17);
	const uint64_t data_start = reserved + (uint64_t)v->fats * fat_sectors +
								(v->root_entries * ENTRY + SECTOR - 1) / SECTOR;
	if (fat_sectors == 0 && v->root_entries == 0) {
		return FAIL(v, "%s", FAT32);
	}
	if (le16(b + 11) != SECTOR || per_cluster == 0 ||
		(per_cluster & (per_cluster - 1)) != 0 || reserved == 0 ||
		v->fats == 0 || v->fats > 2 || v->root_entries == 0 ||
		fat_sectors == 0 || total <= data_start || total > length) {
		return FAIL(v, "%s", DAMAGED);
	}
	v->cluster_bytes = per_cluster * SECTOR;
	v->clusters = (uint32_t)((total - data_start) / per_cluster);
	v->bits = v->clusters < FAT12_CLUSTERS ? 12 : 16;
	v->fat_bytes = fat_sectors * SECTOR;
	v->fat = base + (uint64_t)reserved * SECTOR;
	v->root = v->fat + (uint64_t)v->fats * v->fat_bytes;
	v->data = base + data_start * SECTOR;
	v->hint = 2;
	if (v->clusters >= FAT16_CLUSTERS) {
		return FAIL(v, "%s", FAT32);
	}
	if (fat_offset(v, v->clusters + 1) + 2 > v->fat_bytes) {
		return FAIL(v, "%s", DAMAGED);
	}
	const uint64_t end = base + (uint64_t)total * SECTOR;
	if (end > size) {
		return FAIL(v,
					"The Disk image is shorter than its DOS partition: %llu of "
					"%llu bytes. It is cut off.",
					(unsigned long long)size, (unsigned long long)end);
	}
	return 0;
}

diskview* diskview_open(diskview_read_at read_at, diskview_write_at write_at,
						void* context, uint64_t size, char* error,
						size_t error_size) {
	diskview* v = calloc(1, sizeof *v);
	if (v == NULL) {
		if (error != NULL && error_size > 0) {
			(void)snprintf(error, error_size,
						   "Not enough memory to open the Disk image.");
		}
		return NULL;
	}
	v->read_at = read_at;
	v->write_at = write_at;
	v->context = context;
	begin_operation(v, error, error_size);
	uint64_t base = 0;
	uint64_t length = 0;
	if (locate_dos_partition(v, size, &base, &length) != 0 ||
		parse_volume_layout(v, size, base, length) != 0) {
		free(v);
		return NULL;
	}
	return v;
}

void diskview_close(diskview* view) { free(view); }

typedef struct {
	diskview_each each;
	void* context;
	bool stopped;
} listing;

static int list_entry(diskview* v, const slot* s, void* context) {
	(void)v;
	listing* l = context;
	if (!entry_active(s->raw) || s->raw[0] == '.') {
		return 0;
	}
	diskview_entry e;
	memset(&e, 0, sizeof e);
	shown_name(s->raw, e.name);
	e.attributes = (uint8_t)(s->raw[11] & (DISKVIEW_READ_ONLY |
										   DISKVIEW_HIDDEN | DISKVIEW_SYSTEM |
										   DISKVIEW_FOLDER | DISKVIEW_ARCHIVE));
	e.size = (e.attributes & DISKVIEW_FOLDER) ? 0 : le32(s->raw + 28);
	const uint16_t time = le16(s->raw + 22);
	const uint16_t date = le16(s->raw + 24);
	e.year = (uint16_t)(1980 + (date >> 9));
	e.month = (uint8_t)((date >> 5) & 15U);
	e.day = (uint8_t)(date & 31U);
	e.hour = (uint8_t)(time >> 11);
	e.minute = (uint8_t)((time >> 5) & 63U);
	e.second = (uint8_t)((time & 31U) * 2);
	if (l->each(l->context, &e) != 0) {
		l->stopped = true;
		return 1;
	}
	return 0;
}

int diskview_list(diskview* view, const char* folder, diskview_each each,
				  void* context, char* error, size_t error_size) {
	diskview* v = view;
	begin_operation(v, error, error_size);
	found f;
	if (resolve_path(v, folder, strlen(folder), &f) != 0) {
		return -1;
	}
	if (!f.folder) {
		return FAIL(v, "%s is not a folder.", folder);
	}
	listing l = {each, context, false};
	if (scan_directory(v, f.first, folder, list_entry, &l, NULL) < 0) {
		return -1;
	}
	return l.stopped ? FAIL(v, "The listing of %s was stopped.", folder) : 0;
}

int diskview_find(diskview* view, const char* path, diskview_file* file,
				  char* error, size_t error_size) {
	diskview* v = view;
	begin_operation(v, error, error_size);
	found f;
	if (resolve_path(v, path, strlen(path), &f) != 0) {
		return -1;
	}
	if (f.folder) {
		return FAIL(v, "%s is a folder, not a file.", path);
	}
	*file = (diskview_file){
		.path = path, .size = le32(f.entry.raw + 28), .first = f.first};
	if (file->size > 0 && !valid_cluster(v, f.first)) {
		return FAIL(v, "%s has a broken cluster chain.", path);
	}
	chain_start(&file->chain, f.first);
	return 0;
}

static int next_cluster(diskview* v, diskview_file* file) {
	const int step = chain_next(v, &file->chain, file->path);
	file->index += step > 0;
	return step != 0 ? step
					 : FAIL(v, "%s ends before its size of %u bytes.",
							file->path, (unsigned)file->size);
}

static int read_file(diskview* v, diskview_file* file, uint64_t offset,
					 void* buffer, size_t length) {
	if (offset > file->size || length > file->size - offset) {
		return FAIL(v, "%s holds %u bytes, fewer than the offset %llu.",
					file->path, (unsigned)file->size,
					(unsigned long long)offset + length);
	}
	if (length == 0) {
		return 0;
	}
	const uint32_t wanted = (uint32_t)(offset / v->cluster_bytes);
	if (wanted < file->index) {
		chain_start(&file->chain, file->first);
		file->index = 0;
	}
	while (file->index < wanted) {
		if (next_cluster(v, file) < 0) {
			return -1;
		}
	}
	uint32_t within = (uint32_t)(offset % v->cluster_bytes);
	for (size_t done = 0; done < length; within = 0) {
		const uint64_t at = cluster_offset(v, file->chain.cluster) + within;
		size_t run = v->cluster_bytes - within;
		while (run < length - done) {
			const uint32_t last = file->chain.cluster;
			if (next_cluster(v, file) < 0) {
				return -1;
			}
			if (file->chain.cluster != last + 1) {
				break;
			}
			run += v->cluster_bytes;
		}
		run = run < length - done ? run : length - done;
		if (read_bytes(v, at, (uint8_t*)buffer + done, run) != 0) {
			return -1;
		}
		done += run;
	}
	return 0;
}

int diskview_file_read(diskview* view, diskview_file* file, uint64_t offset,
					   void* buffer, size_t length, char* error,
					   size_t error_size) {
	begin_operation(view, error, error_size);
	return read_file(view, file, offset, buffer, length);
}

int diskview_read(diskview* view, const char* file, uint64_t offset,
				  diskview_sink sink, void* context, char* error,
				  size_t error_size) {
	diskview* v = view;
	diskview_file open;
	if (diskview_find(v, file, &open, error, error_size) != 0) {
		return -1;
	}
	if (offset > open.size) {
		return FAIL(v, "%s holds %u bytes, fewer than the offset %llu.", file,
					(unsigned)open.size, (unsigned long long)offset);
	}
	while (offset < open.size) {
		const size_t length =
			open.size - offset < CHUNK ? (size_t)(open.size - offset) : CHUNK;
		if (read_file(v, &open, offset, v->chunk, length) != 0) {
			return -1;
		}
		if (sink(context, v->chunk, length) != 0) {
			return FAIL(v, "The reading of %s was stopped.", file);
		}
		offset += length;
	}
	return 0;
}

static int write_file_data(diskview* v, const char* file,
						   diskview_source source, void* context,
						   uint32_t* first, uint32_t* size) {
	uint32_t cluster = 0;
	uint32_t within = v->cluster_bytes;
	for (;;) {
		size_t got = 0;
		if (source(context, v->chunk, CHUNK, &got) != 0 || got > CHUNK) {
			return FAIL(v, "The data for %s stopped before its end.", file);
		}
		if (got == 0) {
			return 0;
		}
		if (got > UINT32_MAX - *size) {
			return FAIL(v, "%s is larger than 4 GiB, more than DOS can hold.",
						file);
		}
		for (size_t done = 0; done < got;) {
			if (within == v->cluster_bytes) {
				if (allocate_cluster(v, cluster, &cluster) != 0) {
					return -1;
				}
				if (*first == 0) {
					*first = cluster;
				}
				within = 0;
			}
			const size_t room = v->cluster_bytes - within;
			const size_t n = got - done < room ? got - done : room;
			if (write_bytes(v, cluster_offset(v, cluster) + within,
							v->chunk + done, n) != 0) {
				return -1;
			}
			done += n;
			within += (uint32_t)n;
			*size += (uint32_t)n;
		}
	}
}

static int require_modifiable_entry(diskview* v, const char* path,
									const found* f) {
	if (f->root) {
		return FAIL(v, "The root folder cannot be changed.");
	}
	if (f->entry.raw[11] & (DISKVIEW_READ_ONLY | DISKVIEW_SYSTEM)) {
		return FAIL(v, "%s is read-only or a system file in DOS.", path);
	}
	return 0;
}

static int require_replaceable(diskview* v, const char* file, const found* f) {
	if (f->entry.raw[11] & DISKVIEW_FOLDER) {
		return FAIL(v, "%s is a folder, not a file.", file);
	}
	return require_modifiable_entry(v, file, f) != 0
			   ? -1
			   : check_cluster_chain(v, f->first, file);
}

int diskview_write(diskview* view, const char* file, time_t modified,
				   bool replace, diskview_source source, void* context,
				   char* stored, char* error, size_t error_size) {
	diskview* v = view;
	begin_operation(v, error, error_size);
	found parent;
	const char* name = NULL;
	size_t length = 0;
	uint8_t key[KEY];
	found old;
	memset(&old, 0, sizeof old);
	if (require_writable(v) != 0 ||
		parent_folder(v, file, &parent, &name, &length) != 0) {
		return -1;
	}
	const int exists = new_key(v, file, name, length, parent.first, false, key,
							   replace ? &old.entry : NULL);
	old.first = le16(old.entry.raw + 26);
	slot s = old.entry;
	if (exists < 0 || (exists > 0 ? require_replaceable(v, file, &old)
								  : allocate_directory_slot(v, parent.first,
															file, &s)) != 0) {
		return -1;
	}
	uint32_t first = 0;
	uint32_t size = 0;
	if (write_file_data(v, file, source, context, &first, &size) != 0) {
		char reason[256];
		(void)snprintf(reason, sizeof reason, "%s",
					   v->error_size > 0 ? v->error : "");
		(void)free_cluster_chain(v, first, file);
		return FAIL(v, "%s Nothing was written.", reason);
	}
	if (exists > 0) {
		stamp(s.raw, modified);
		put16(s.raw + 26, first);
		put32(s.raw + 28, size);
	} else {
		make_entry(s.raw, key, DISKVIEW_ARCHIVE, modified, first, size);
	}
	if (write_bytes(v, s.offset, s.raw, ENTRY) != 0 ||
		free_cluster_chain(v, old.first, file) != 0) {
		return -1;
	}
	report_name(key, stored);
	return 0;
}

int diskview_make_folder(diskview* view, const char* folder, time_t modified,
						 char* stored, char* error, size_t error_size) {
	diskview* v = view;
	begin_operation(v, error, error_size);
	found parent;
	const char* name = NULL;
	size_t length = 0;
	uint8_t key[KEY];
	slot s;
	uint32_t cluster = 0;
	if (require_writable(v) != 0 ||
		parent_folder(v, folder, &parent, &name, &length) != 0 ||
		new_key(v, folder, name, length, parent.first, true, key, NULL) != 0 ||
		allocate_directory_slot(v, parent.first, folder, &s) != 0 ||
		allocate_cluster(v, 0, &cluster) != 0 ||
		zero_cluster(v, cluster) != 0) {
		return -1;
	}
	uint8_t dots[2 * ENTRY];
	uint8_t dot_key[KEY];
	memset(dot_key, ' ', KEY);
	dot_key[0] = '.';
	make_entry(dots, dot_key, DISKVIEW_FOLDER, modified, cluster, 0);
	dot_key[1] = '.';
	make_entry(dots + ENTRY, dot_key, DISKVIEW_FOLDER, modified, parent.first,
			   0);
	make_entry(s.raw, key, DISKVIEW_FOLDER, modified, cluster, 0);
	if (write_bytes(v, cluster_offset(v, cluster), dots, sizeof dots) != 0 ||
		write_bytes(v, s.offset, s.raw, ENTRY) != 0) {
		return -1;
	}
	report_name(key, stored);
	return 0;
}

static int content(diskview* v, const slot* s, void* context) {
	(void)v;
	(void)context;
	return entry_active(s->raw) && s->raw[0] != '.' ? 1 : 0;
}

int diskview_delete(diskview* view, const char* path, char* error,
					size_t error_size) {
	diskview* v = view;
	begin_operation(v, error, error_size);
	found f;
	if (require_writable(v) != 0 ||
		resolve_path(v, path, strlen(path), &f) != 0 ||
		require_modifiable_entry(v, path, &f) != 0) {
		return -1;
	}
	if (f.folder) {
		const int result =
			scan_directory(v, f.first, path, content, NULL, NULL);
		if (result != 0) {
			return result < 0 ? -1
							  : FAIL(v, "The folder %s is not empty.", path);
		}
	}
	const uint8_t mark = DELETED;
	if (free_cluster_chain(v, f.first, path) != 0 ||
		write_bytes(v, f.entry.offset, &mark, 1) != 0) {
		return -1;
	}
	return 0;
}

int diskview_rename(diskview* view, const char* path, const char* name,
					char* stored, char* error, size_t error_size) {
	diskview* v = view;
	begin_operation(v, error, error_size);
	found f;
	uint8_t key[KEY];
	const size_t length = strlen(name);
	if (require_writable(v) != 0 ||
		resolve_path(v, path, strlen(path), &f) != 0 ||
		require_modifiable_entry(v, path, &f) != 0) {
		return -1;
	}
	if (separator(name, name + length) != name + length) {
		return FAIL(v, "A new name holds no folder separator.");
	}
	if (new_key(v, path, name, length, f.parent, f.folder, key, NULL) != 0) {
		return -1;
	}
	if (write_bytes(v, f.entry.offset, key, KEY) != 0) {
		return -1;
	}
	report_name(key, stored);
	return 0;
}
