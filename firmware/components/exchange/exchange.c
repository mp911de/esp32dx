#define _POSIX_C_SOURCE 200809L

#include "exchange.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "shortname.h"
#include "storage.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_LINUX)
#include "psram.h"

static void* take(size_t size) { return psram_take(PSRAM_EXCHANGE, size); }

static void give(void* memory) { psram_give(PSRAM_EXCHANGE, memory); }
#else
static void* take(size_t size) { return malloc(size); }

static void give(void* memory) { free(memory); }
#endif

enum {
	SECTOR = EXCHANGE_SECTOR,
	SYSTEM_SECTORS = 16,
	DESCRIPTOR_SECTORS = 2,
	MAX_LEVELS = 8,
	INITIAL_ENTRIES = 64,
	NAME_LENGTH = 8,
	EXTENSION_LENGTH = 3,
	IDENTIFIER_LENGTH = NAME_LENGTH + EXTENSION_LENGTH + 3,
	RECORD_LENGTH = 34,
	PATH_LENGTH = 1024,
	PADDING_SECTORS = 150,
};

#define FAIL(b, ...)                                                 \
	(((b)->error_size > 0                                            \
		  ? (void)snprintf((b)->error, (b)->error_size, __VA_ARGS__) \
		  : (void)0),                                                \
	 -1)

static const uint8_t STANDARD[] = {'C', 'D', '0', '0', '1'};
static const uint8_t VOLUME[] = {'E', 'X', 'C', 'H', 'A', 'N', 'G', 'E'};

typedef struct {
	char* name;
	char base[NAME_LENGTH + 1];
	char extension[EXTENSION_LENGTH + 1];
	bool directory;
	bool named;
	int parent;
	int level;
	int number;
	uint32_t size;
	uint32_t extent;
	time_t modified;
} entry;

struct ExchangeDisc {
	entry* entries;
	int count;
	int capacity;
	int directories;
	size_t name_bytes;
	dev_t output_device;
	ino_t output_inode;
	size_t root_length;
	size_t used;
	uint8_t* metadata;
	size_t metadata_size;
	size_t metadata_written;
	uint32_t sectors;
	StorageHold* hold;
	char* error;
	size_t error_size;
	char path[PATH_LENGTH];
	uint8_t sector[SECTOR];
};

typedef struct ExchangeDisc builder;

_Static_assert(sizeof(entry) <= EXCHANGE_ENTRY_BYTES,
			   "an Exchange entry fits its budgeted size");

static const char* shown(const builder* b) {
	return b->path[b->root_length] == '/' ? b->path + b->root_length + 1
										  : b->path;
}

static int append(builder* b, const char* name) {
	const size_t length = strlen(b->path);
	const int written =
		snprintf(b->path + length, sizeof b->path - length, "/%s", name);
	if (written < 0 || (size_t)written >= sizeof b->path - length) {
		b->path[length] = '\0';
		return FAIL(b, "The path of %s/%s is too long.", shown(b), name);
	}
	return 0;
}

static int path_of(builder* b, int index) {
	if (index == 0) {
		b->path[b->root_length] = '\0';
		return 0;
	}
	if (path_of(b, b->entries[index].parent) != 0) {
		return -1;
	}
	return append(b, b->entries[index].name);
}

static bool is_d_character(unsigned char c) {
	return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static const shortname_medium ISO9660 = {is_d_character, false};

static size_t medium_name(const char* name, char* to) {
	size_t written = 0;
	for (const unsigned char* c = (const unsigned char*)name; *c != '\0'; c++) {
		if ((*c & 0xC0U) == 0x80U) {
			continue;
		}
		to[written++] = *c >= 0x80U                ? '\x7F'
						: (*c >= 'a' && *c <= 'z') ? (char)(*c - 'a' + 'A')
												   : (char)*c;
	}
	return written;
}

typedef struct {
	const builder* b;
	int first;
} siblings;

static bool taken(void* context, const shortname* candidate) {
	const siblings* s = context;
	for (int i = s->first; i < s->b->count; i++) {
		const entry* other = &s->b->entries[i];
		if (other->named && strcmp(other->base, candidate->base) == 0 &&
			strcmp(other->extension, candidate->extension) == 0) {
			return true;
		}
	}
	return false;
}

static void assign(entry* e, const shortname* name) {
	memcpy(e->base, name->base, sizeof e->base);
	memcpy(e->extension, name->extension, sizeof e->extension);
	e->named = true;
}

static void name_exact(builder* b, int first, entry* e) {
	char name[PATH_LENGTH];
	siblings s = {b, first};
	shortname result;
	if (shortname_exact(&ISO9660, name, medium_name(e->name, name),
						e->directory, &result) &&
		!taken(&s, &result)) {
		assign(e, &result);
	}
}

static int name_mapped(builder* b, int first, entry* e) {
	char name[PATH_LENGTH];
	siblings s = {b, first};
	shortname result;
	if (!shortname_mapped(&ISO9660, name, medium_name(e->name, name),
						  e->directory, taken, &s, &result)) {
		return FAIL(b, "Too many names in one folder map to %s.", result.base);
	}
	assign(e, &result);
	return 0;
}

static int by_name(const void* left, const void* right) {
	return strcmp(((const entry*)left)->name, ((const entry*)right)->name);
}

static int by_identifier(const void* left, const void* right) {
	const entry* l = left;
	const entry* r = right;
	const int base = strcmp(l->base, r->base);
	return base != 0 ? base : strcmp(l->extension, r->extension);
}

static int name_children(builder* b, int first) {
	const size_t count = (size_t)(b->count - first);
	qsort(b->entries + first, count, sizeof(entry), by_name);
	for (int i = first; i < b->count; i++) {
		name_exact(b, first, &b->entries[i]);
	}
	for (int i = first; i < b->count; i++) {
		if (!b->entries[i].named &&
			name_mapped(b, first, &b->entries[i]) != 0) {
			return -1;
		}
	}
	qsort(b->entries + first, count, sizeof(entry), by_identifier);
	return 0;
}

static int add_entry(builder* b, int parent, const char* name,
					 const struct stat* status) {
	const bool directory = S_ISDIR(status->st_mode);
	if (!directory && !S_ISREG(status->st_mode)) {
		return FAIL(b,
					"%s is neither a file nor a folder. An Exchange disc holds "
					"only files and folders.",
					shown(b));
	}
	if (directory && b->entries[parent].level == MAX_LEVELS) {
		return FAIL(b,
					"The folder %s is nested too deep. An Exchange disc holds "
					"%d levels of folders.",
					shown(b), MAX_LEVELS - 1);
	}
	if (directory && ++b->directories > EXCHANGE_MAX_FOLDERS) {
		return FAIL(b,
					"The folder holds more than %d folders, more than an "
					"Exchange disc can hold.",
					EXCHANGE_MAX_FOLDERS);
	}
	if (b->count == EXCHANGE_MAX_ENTRIES) {
		return FAIL(b,
					"The folder holds more than %d files and folders, more "
					"than an Exchange disc can hold.",
					EXCHANGE_MAX_ENTRIES - 1);
	}
	const size_t length = strlen(name) + 1;
	if (length > EXCHANGE_NAME_BYTES - b->name_bytes) {
		return FAIL(b,
					"The names in the folder are longer than an Exchange disc "
					"can hold: %d bytes in all.",
					EXCHANGE_NAME_BYTES);
	}
	if (!directory && (status->st_size < 0 || status->st_size > INT32_MAX)) {
		return FAIL(b,
					"The file %s is 2 GiB or larger. An Exchange disc holds "
					"files up to 2 GiB.",
					shown(b));
	}
	if (b->count == b->capacity) {
		const int capacity = b->capacity * 2 < EXCHANGE_MAX_ENTRIES
								 ? b->capacity * 2
								 : EXCHANGE_MAX_ENTRIES;
		entry* grown = take((size_t)capacity * sizeof(entry));
		if (grown == NULL) {
			return FAIL(
				b,
				"Not enough memory for the folder list of the Exchange disc.");
		}
		memcpy(grown, b->entries, (size_t)b->count * sizeof(entry));
		give(b->entries);
		b->entries = grown;
		b->capacity = capacity;
	}
	entry* e = &b->entries[b->count];
	memset(e, 0, sizeof *e);
	e->name = take(length);
	if (e->name == NULL) {
		return FAIL(
			b, "Not enough memory for the folder list of the Exchange disc.");
	}
	memcpy(e->name, name, length);
	b->name_bytes += length;
	e->directory = directory;
	e->parent = parent;
	e->level = b->entries[parent].level + 1;
	e->size = directory ? 0 : (uint32_t)status->st_size;
	e->modified = status->st_mtime;
	b->count++;
	return 0;
}

static int scan_directory(builder* b, int index) {
	if (path_of(b, index) != 0) {
		return -1;
	}
	const size_t length = strlen(b->path);
	DIR* directory = opendir(b->path);
	if (directory == NULL) {
		return FAIL(b, "Cannot read the folder %s: %s.", shown(b),
					strerror(errno));
	}
	const int first = b->count;
	int result = 0;
	for (const struct dirent* item = readdir(directory);
		 item != NULL && result == 0; item = readdir(directory)) {
		if (item->d_name[0] == '.') {
			continue;
		}
		b->path[length] = '\0';
		struct stat status;
		result = append(b, item->d_name);
		if (result == 0 && stat(b->path, &status) != 0) {
			result = FAIL(b, "Cannot read %s: %s.", shown(b), strerror(errno));
		}
		if (result == 0 && (status.st_dev != b->output_device ||
							status.st_ino != b->output_inode)) {
			result = add_entry(b, index, item->d_name, &status);
		}
	}
	(void)closedir(directory);
	return result == 0 ? name_children(b, first) : result;
}

static void le16(uint8_t* p, uint32_t value) {
	p[0] = (uint8_t)(value & 0xFFU);
	p[1] = (uint8_t)((value >> 8) & 0xFFU);
}

static void be16(uint8_t* p, uint32_t value) {
	p[0] = (uint8_t)((value >> 8) & 0xFFU);
	p[1] = (uint8_t)(value & 0xFFU);
}

static void le32(uint8_t* p, uint32_t value) {
	le16(p, value & 0xFFFFU);
	le16(p + 2, value >> 16);
}

static void be32(uint8_t* p, uint32_t value) {
	be16(p, value >> 16);
	be16(p + 2, value & 0xFFFFU);
}

static void both16(uint8_t* p, uint32_t value) {
	le16(p, value);
	be16(p + 2, value);
}

static void both32(uint8_t* p, uint32_t value) {
	le32(p, value);
	be32(p + 4, value);
}

static uint8_t clamp(int value, int low, int high) {
	return (uint8_t)(value < low ? low : value > high ? high : value);
}

static void date(uint8_t* p, time_t when) {
	struct tm t;
	memset(&t, 0, sizeof t);
	if (gmtime_r(&when, &t) == NULL) {
		t.tm_year = 70;
		t.tm_mday = 1;
	}
	p[0] = clamp(t.tm_year, 0, 255);
	p[1] = clamp(t.tm_mon + 1, 1, 12);
	p[2] = clamp(t.tm_mday, 1, 31);
	p[3] = clamp(t.tm_hour, 0, 23);
	p[4] = clamp(t.tm_min, 0, 59);
	p[5] = clamp(t.tm_sec, 0, 59);
	p[6] = 0;
}

static size_t identifier(const entry* e, char* to) {
	if (e->directory) {
		const size_t length = strlen(e->base);
		memcpy(to, e->base, length);
		return length;
	}
	const int length =
		snprintf(to, IDENTIFIER_LENGTH + 1, "%s.%s;1", e->base, e->extension);
	return length < 0 ? 0 : (size_t)length;
}

static size_t record_length(size_t identifier_length) {
	return RECORD_LENGTH - 1 + identifier_length +
		   (identifier_length % 2 == 0 ? 1 : 0);
}

static size_t directory_record(uint8_t* r, const entry* e, const char* id,
							   size_t id_length) {
	const size_t length = record_length(id_length);
	memset(r, 0, length);
	r[0] = (uint8_t)length;
	both32(r + 2, e->extent);
	both32(r + 10, e->size);
	date(r + 18, e->modified);
	r[25] = e->directory ? 2 : 0;
	both16(r + 28, 1);
	r[32] = (uint8_t)id_length;
	memcpy(r + 33, id, id_length);
	return length;
}

static uint32_t directory_size(const builder* b, int index) {
	uint32_t sectors = 1;
	size_t used = 2 * RECORD_LENGTH;
	for (int i = 1; i < b->count; i++) {
		if (b->entries[i].parent != index) {
			continue;
		}
		char id[IDENTIFIER_LENGTH + 1];
		const size_t length = record_length(identifier(&b->entries[i], id));
		if (used + length > SECTOR) {
			sectors++;
			used = 0;
		}
		used += length;
	}
	return sectors * SECTOR;
}

static size_t path_record_length(const builder* b, int index) {
	const size_t length = index == 0 ? 1 : strlen(b->entries[index].base);
	return 8 + length + length % 2;
}

static int write_all(builder* b, const uint8_t* data, size_t length) {
	if (length > b->metadata_size - b->metadata_written) {
		return FAIL(b, "The Exchange disc metadata exceeds its layout.");
	}
	memcpy(b->metadata + b->metadata_written, data, length);
	b->metadata_written += length;
	return 0;
}

static int flush(builder* b) {
	const int result = write_all(b, b->sector, SECTOR);
	memset(b->sector, 0, SECTOR);
	b->used = 0;
	return result;
}

static int put(builder* b, const uint8_t* data, size_t length) {
	while (length > 0) {
		const size_t room = SECTOR - b->used;
		const size_t n = length < room ? length : room;
		memcpy(b->sector + b->used, data, n);
		b->used += n;
		data += n;
		length -= n;
		if (b->used == SECTOR && flush(b) != 0) {
			return -1;
		}
	}
	return 0;
}

static int pad(builder* b) { return b->used > 0 ? flush(b) : 0; }

static uint32_t layout(builder* b, uint32_t* path_table_size,
					   uint32_t* path_table_sectors) {
	uint32_t size = 0;
	int number = 0;
	for (int i = 0; i < b->count; i++) {
		if (b->entries[i].directory) {
			b->entries[i].number = ++number;
			size += (uint32_t)path_record_length(b, i);
		}
	}
	*path_table_size = size;
	*path_table_sectors = (size + SECTOR - 1) / SECTOR;
	uint32_t next =
		SYSTEM_SECTORS + DESCRIPTOR_SECTORS + 2 * *path_table_sectors;
	for (int i = 0; i < b->count; i++) {
		if (b->entries[i].directory) {
			b->entries[i].extent = next;
			b->entries[i].size = directory_size(b, i);
			next += b->entries[i].size / SECTOR;
		}
	}
	for (int i = 0; i < b->count; i++) {
		if (!b->entries[i].directory) {
			b->entries[i].extent = next;
			next += (b->entries[i].size + SECTOR - 1) / SECTOR;
		}
	}
	return next + PADDING_SECTORS;
}

static int write_descriptors(builder* b, uint32_t total,
							 uint32_t path_table_size,
							 uint32_t path_table_sectors) {
	uint8_t* v = b->sector;
	v[0] = 1;
	memcpy(v + 1, STANDARD, sizeof STANDARD);
	v[6] = 1;
	memset(v + 8, ' ', 64);
	memcpy(v + 40, VOLUME, sizeof VOLUME);
	both32(v + 80, total);
	both16(v + 120, 1);
	both16(v + 124, 1);
	both16(v + 128, SECTOR);
	both32(v + 132, path_table_size);
	le32(v + 140, SYSTEM_SECTORS + DESCRIPTOR_SECTORS);
	be32(v + 148, SYSTEM_SECTORS + DESCRIPTOR_SECTORS + path_table_sectors);
	(void)directory_record(v + 156, &b->entries[0], "", 1);
	memset(v + 190, ' ', 623);
	for (int i = 0; i < 4; i++) {
		memset(v + 813 + i * 17, '0', 16);
	}
	v[881] = 1;
	if (flush(b) != 0) {
		return -1;
	}
	v[0] = 255;
	memcpy(v + 1, STANDARD, sizeof STANDARD);
	v[6] = 1;
	return flush(b);
}

static int write_path_table(builder* b, bool big_endian) {
	for (int i = 0; i < b->count; i++) {
		const entry* e = &b->entries[i];
		if (!e->directory) {
			continue;
		}
		uint8_t r[8 + NAME_LENGTH + 1];
		memset(r, 0, sizeof r);
		const size_t length = path_record_length(b, i);
		r[0] = (uint8_t)(i == 0 ? 1 : strlen(e->base));
		(big_endian ? be32 : le32)(r + 2, e->extent);
		(big_endian ? be16 : le16)(r + 6,
								   (uint32_t)b->entries[e->parent].number);
		if (i != 0) {
			memcpy(r + 8, e->base, strlen(e->base));
		}
		if (put(b, r, length) != 0) {
			return -1;
		}
	}
	return pad(b);
}

static int write_directories(builder* b) {
	for (int d = 0; d < b->count; d++) {
		const entry* e = &b->entries[d];
		if (!e->directory) {
			continue;
		}
		uint8_t r[RECORD_LENGTH + IDENTIFIER_LENGTH + 1];
		if (put(b, r, directory_record(r, e, "", 1)) != 0 ||
			put(b, r, directory_record(r, &b->entries[e->parent], "\1", 1)) !=
				0) {
			return -1;
		}
		for (int i = d + 1; i < b->count; i++) {
			if (b->entries[i].parent != d) {
				continue;
			}
			char id[IDENTIFIER_LENGTH + 1];
			const size_t length = directory_record(
				r, &b->entries[i], id, identifier(&b->entries[i], id));
			if ((b->used + length > SECTOR && pad(b) != 0) ||
				put(b, r, length) != 0) {
				return -1;
			}
		}
		if (pad(b) != 0) {
			return -1;
		}
	}
	return 0;
}

static int prepare_metadata(builder* b) {
	uint32_t path_table_size = 0;
	uint32_t path_table_sectors = 0;
	b->sectors = layout(b, &path_table_size, &path_table_sectors);
	uint32_t metadata_sectors =
		SYSTEM_SECTORS + DESCRIPTOR_SECTORS + 2 * path_table_sectors;
	for (int i = 0; i < b->count; i++) {
		if (b->entries[i].directory) {
			metadata_sectors += b->entries[i].size / SECTOR;
		}
	}
	if (metadata_sectors != 0 && SIZE_MAX / metadata_sectors < SECTOR) {
		return FAIL(b, "The Exchange disc metadata is too large.");
	}
	b->metadata_size = (size_t)(metadata_sectors - SYSTEM_SECTORS) * SECTOR;
	if (b->metadata_size > EXCHANGE_METADATA_BYTES) {
		return FAIL(b,
					"The Exchange disc metadata needs %zu bytes, more than the "
					"%zu an Exchange disc can hold.",
					b->metadata_size, (size_t)EXCHANGE_METADATA_BYTES);
	}
	b->metadata = take(b->metadata_size);
	if (b->metadata == NULL) {
		return FAIL(b, "Not enough memory for the Exchange disc metadata.");
	}
	return write_descriptors(b, b->sectors, path_table_size,
							 path_table_sectors) != 0 ||
				   write_path_table(b, false) != 0 ||
				   write_path_table(b, true) != 0 || write_directories(b) != 0
			   ? -1
			   : 0;
}

static int scan(builder* b, const char* folder) {
	struct stat status;
	if (stat(folder, &status) != 0 || !S_ISDIR(status.st_mode)) {
		return FAIL(b, "%s is not a folder.", folder);
	}
	b->capacity = INITIAL_ENTRIES;
	b->directories = 1;
	b->entries = take((size_t)b->capacity * sizeof(entry));
	if (b->entries == NULL) {
		return FAIL(
			b, "Not enough memory for the folder list of the Exchange disc.");
	}
	memset(b->entries, 0, sizeof(entry));
	b->count = 1;
	b->entries[0].directory = true;
	b->entries[0].level = 1;
	b->entries[0].modified = status.st_mtime;
	for (int i = 0; i < b->count; i++) {
		if (b->entries[i].directory && scan_directory(b, i) != 0) {
			return -1;
		}
	}
	return 0;
}

void exchange_disc_close(ExchangeDisc* disc) {
	if (disc == NULL) {
		return;
	}
	for (int i = 0; i < disc->count; i++) {
		give(disc->entries[i].name);
	}
	give(disc->entries);
	give(disc->metadata);
	storage_release(disc->hold);
	free(disc);
}

static ExchangeDisc* open_disc(const char* folder, int output, char* error,
							   size_t error_size) {
	if (error != NULL && error_size > 0) {
		error[0] = '\0';
	}
	builder* b = calloc(1, sizeof *b);
	if (b == NULL) {
		if (error != NULL && error_size > 0) {
			(void)snprintf(error, error_size,
						   "Not enough memory to build the Exchange disc.");
		}
		return NULL;
	}
	b->error = error;
	b->error_size = error != NULL ? error_size : 0;
	if (folder == NULL || strlen(folder) >= PATH_LENGTH) {
		(void)FAIL(b, "The path of the folder is too long.");
		exchange_disc_close(b);
		return NULL;
	}
	size_t length = strlen(folder);
	while (length > 1 && folder[length - 1] == '/') {
		length--;
	}
	memcpy(b->path, folder, length);
	b->root_length = (length == 1 && folder[0] == '/') ? 0 : length;
	struct stat status;
	int result = 0;
	if (stat(folder, &status) != 0 || !S_ISDIR(status.st_mode)) {
		result = FAIL(b, "%s is not a folder.", folder);
	} else if (output >= 0) {
		if (fstat(output, &status) != 0) {
			result =
				FAIL(b, "Cannot inspect the disc image: %s.", strerror(errno));
		} else {
			b->output_device = status.st_dev;
			b->output_inode = status.st_ino;
		}
	} else {
		b->hold = storage_hold(folder);
		if (b->hold == NULL) {
			result = FAIL(b, "Cannot hold the folder %s: %s.", folder,
						  strerror(errno));
		}
	}
	if (result == 0) {
		result = scan(b, folder);
	}
	if (result == 0) {
		result = prepare_metadata(b);
	}
	if (result != 0) {
		exchange_disc_close(b);
		return NULL;
	}
	b->error = NULL;
	b->error_size = 0;
	return b;
}

ExchangeDisc* exchange_disc_open(const char* folder, char* error,
								 size_t error_size) {
	return open_disc(folder, -1, error, error_size);
}

uint32_t exchange_disc_sectors(const ExchangeDisc* disc) {
	return disc->sectors;
}

static int read_sector(builder* b, uint32_t sector, uint8_t* data) {
	memset(data, 0, SECTOR);
	if (sector < SYSTEM_SECTORS) {
		return 0;
	}
	const uint32_t metadata_sector = sector - SYSTEM_SECTORS;
	if (metadata_sector < b->metadata_size / SECTOR) {
		memcpy(data, b->metadata + (size_t)metadata_sector * SECTOR, SECTOR);
		return 0;
	}
	for (int i = 1; i < b->count; i++) {
		const entry* e = &b->entries[i];
		if (e->directory || sector < e->extent ||
			sector - e->extent >= (e->size + SECTOR - 1) / SECTOR) {
			continue;
		}
		if (path_of(b, i) != 0) {
			errno = ENAMETOOLONG;
			return -1;
		}
		const int input = open(b->path, O_RDONLY);
		if (input < 0) {
			return -1;
		}
		const uint32_t offset = (sector - e->extent) * SECTOR;
		const uint32_t remaining = e->size - offset;
		const size_t wanted = remaining < SECTOR ? remaining : SECTOR;
		int result = lseek(input, (off_t)offset, SEEK_SET) < 0 ? -1 : 0;
		size_t done = 0;
		while (result == 0 && done < wanted) {
			const ssize_t got = read(input, data + done, wanted - done);
			if (got < 0 && errno == EINTR) {
				continue;
			}
			if (got <= 0) {
				if (got == 0) {
					errno = EIO;
				}
				result = -1;
			} else {
				done += (size_t)got;
			}
		}
		const int saved = errno;
		if (close(input) != 0 && result == 0) {
			return -1;
		}
		errno = saved;
		return result;
	}
	return 0;
}

int exchange_disc_read(ExchangeDisc* disc, uint32_t sector, uint8_t* data,
					   uint32_t count) {
	if (disc == NULL || sector > disc->sectors ||
		count > disc->sectors - sector || (count > 0 && data == NULL) ||
		(count != 0 && SIZE_MAX / count < SECTOR)) {
		errno = EINVAL;
		return -1;
	}
	for (uint32_t i = 0; i < count; i++) {
		if (read_sector(disc, sector + i, data + (size_t)i * SECTOR) != 0) {
			return -1;
		}
	}
	return 0;
}

int exchange_iso_build(const char* folder, const char* iso_path, char* error,
					   size_t error_size) {
	const int output = open(iso_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (output < 0) {
		if (error != NULL && error_size > 0) {
			(void)snprintf(error, error_size,
						   "Cannot create the disc image %s: %s.", iso_path,
						   strerror(errno));
		}
		return -1;
	}
	ExchangeDisc* b = open_disc(folder, output, error, error_size);
	int result = b != NULL ? 0 : -1;
	for (uint32_t sector = 0; b != NULL && sector < b->sectors && result == 0;
		 sector++) {
		result = exchange_disc_read(b, sector, b->sector, 1);
		size_t done = 0;
		while (result == 0 && done < SECTOR) {
			const ssize_t written =
				write(output, b->sector + done, SECTOR - done);
			if (written < 0 && errno == EINTR) {
				continue;
			}
			if (written <= 0) {
				result = -1;
			} else {
				done += (size_t)written;
			}
		}
	}
	if (close(output) != 0 && result == 0) {
		result = -1;
	}
	if (result != 0) {
		if (b != NULL && error != NULL && error_size > 0) {
			(void)snprintf(error, error_size,
						   "Cannot write the disc image %s: %s.", iso_path,
						   strerror(errno));
		}
		(void)unlink(iso_path);
	}
	exchange_disc_close(b);
	return result;
}
