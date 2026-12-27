#define _POSIX_C_SOURCE 200809L

#include "exchange-disc.h"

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

static void* allocate_disc_memory(size_t size) {
	return psram_take(PSRAM_EXCHANGE, size);
}

static void free_disc_memory(void* memory) {
	psram_give(PSRAM_EXCHANGE, memory);
}
#else
static void* allocate_disc_memory(size_t size) { return malloc(size); }

static void free_disc_memory(void* memory) { free(memory); }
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

#define FAIL(disc, ...)                                                    \
	(((disc)->error_size > 0                                               \
		  ? (void)snprintf((disc)->error, (disc)->error_size, __VA_ARGS__) \
		  : (void)0),                                                      \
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
} IsoEntry;

struct ExchangeDisc {
	IsoEntry* entries;
	int count;
	int capacity;
	int directories;
	size_t name_bytes;
	const char* output;
	int input;
	int input_entry;
	size_t root_length;
	size_t used;
	uint8_t* metadata;
	size_t metadata_size;
	size_t metadata_written;
	uint32_t sectors;
	uint8_t* ahead_memory;
	uint8_t* ahead;
	uint32_t ahead_sector;
	uint32_t ahead_count;
	uint32_t next_sector;
	StorageHold* hold;
	char* error;
	size_t error_size;
	char path[PATH_LENGTH];
	uint8_t sector[SECTOR];
};

_Static_assert(sizeof(IsoEntry) <= EXCHANGE_ENTRY_BYTES,
			   "an Exchange entry fits its budgeted size");

static const char* relative_path(const ExchangeDisc* disc) {
	return disc->path[disc->root_length] == '/'
			   ? disc->path + disc->root_length + 1
			   : disc->path;
}

static int append_path_component(ExchangeDisc* disc, const char* name) {
	const size_t length = strlen(disc->path);
	const int written =
		snprintf(disc->path + length, sizeof disc->path - length, "/%s", name);
	if (written < 0 || (size_t)written >= sizeof disc->path - length) {
		disc->path[length] = '\0';
		return FAIL(disc, "The path of %s/%s is too long.", relative_path(disc),
					name);
	}
	return 0;
}

static int resolve_entry_path(ExchangeDisc* disc, int index) {
	if (index == 0) {
		disc->path[disc->root_length] = '\0';
		return 0;
	}
	if (resolve_entry_path(disc, disc->entries[index].parent) != 0) {
		return -1;
	}
	return append_path_component(disc, disc->entries[index].name);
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
	const ExchangeDisc* disc;
	int first;
} IsoSiblings;

static bool identifier_in_use(void* context, const shortname* candidate) {
	const IsoSiblings* s = context;
	for (int i = s->first; i < s->disc->count; i++) {
		const IsoEntry* other = &s->disc->entries[i];
		if (other->named && strcmp(other->base, candidate->base) == 0 &&
			strcmp(other->extension, candidate->extension) == 0) {
			return true;
		}
	}
	return false;
}

static void assign_identifier(IsoEntry* entry, const shortname* name) {
	memcpy(entry->base, name->base, sizeof entry->base);
	memcpy(entry->extension, name->extension, sizeof entry->extension);
	entry->named = true;
}

static void assign_exact_identifier(ExchangeDisc* disc, int first,
									IsoEntry* entry) {
	char name[PATH_LENGTH];
	IsoSiblings s = {disc, first};
	shortname result;
	if (shortname_exact(&ISO9660, name, medium_name(entry->name, name),
						entry->directory, &result) &&
		!identifier_in_use(&s, &result)) {
		assign_identifier(entry, &result);
	}
}

static int assign_mapped_identifier(ExchangeDisc* disc, int first,
									IsoEntry* entry) {
	char name[PATH_LENGTH];
	IsoSiblings s = {disc, first};
	shortname result;
	if (!shortname_mapped(&ISO9660, name, medium_name(entry->name, name),
						  entry->directory, identifier_in_use, &s, &result)) {
		return FAIL(disc, "Too many names in one folder map to %s.",
					result.base);
	}
	assign_identifier(entry, &result);
	return 0;
}

static int by_name(const void* left, const void* right) {
	return strcmp(((const IsoEntry*)left)->name,
				  ((const IsoEntry*)right)->name);
}

static int by_identifier(const void* left, const void* right) {
	const IsoEntry* l = left;
	const IsoEntry* r = right;
	const int base = strcmp(l->base, r->base);
	return base != 0 ? base : strcmp(l->extension, r->extension);
}

static int name_children(ExchangeDisc* disc, int first) {
	const size_t count = (size_t)(disc->count - first);
	qsort(disc->entries + first, count, sizeof(IsoEntry), by_name);
	for (int i = first; i < disc->count; i++) {
		assign_exact_identifier(disc, first, &disc->entries[i]);
	}
	for (int i = first; i < disc->count; i++) {
		if (!disc->entries[i].named &&
			assign_mapped_identifier(disc, first, &disc->entries[i]) != 0) {
			return -1;
		}
	}
	qsort(disc->entries + first, count, sizeof(IsoEntry), by_identifier);
	return 0;
}

static int add_entry(ExchangeDisc* disc, int parent, const char* name,
					 const struct stat* status) {
	const bool directory = S_ISDIR(status->st_mode);
	if (!directory && !S_ISREG(status->st_mode)) {
		return FAIL(disc,
					"%s is neither a file nor a folder. An Exchange disc holds "
					"only files and folders.",
					relative_path(disc));
	}
	if (directory && disc->entries[parent].level == MAX_LEVELS) {
		return FAIL(disc,
					"The folder %s is nested too deep. An Exchange disc holds "
					"%d levels of folders.",
					relative_path(disc), MAX_LEVELS - 1);
	}
	if (directory && ++disc->directories > EXCHANGE_MAX_FOLDERS) {
		return FAIL(disc,
					"The folder holds more than %d folders, more than an "
					"Exchange disc can hold.",
					EXCHANGE_MAX_FOLDERS);
	}
	if (disc->count == EXCHANGE_MAX_ENTRIES) {
		return FAIL(disc,
					"The folder holds more than %d files and folders, more "
					"than an Exchange disc can hold.",
					EXCHANGE_MAX_ENTRIES - 1);
	}
	const size_t length = strlen(name) + 1;
	if (length > EXCHANGE_NAME_BYTES - disc->name_bytes) {
		return FAIL(disc,
					"The names in the folder are longer than an Exchange disc "
					"can hold: %d bytes in all.",
					EXCHANGE_NAME_BYTES);
	}
	if (!directory && (status->st_size < 0 || status->st_size > INT32_MAX)) {
		return FAIL(disc,
					"The file %s is 2 GiB or larger. An Exchange disc holds "
					"files up to 2 GiB.",
					relative_path(disc));
	}
	if (disc->count == disc->capacity) {
		const int capacity = disc->capacity * 2 < EXCHANGE_MAX_ENTRIES
								 ? disc->capacity * 2
								 : EXCHANGE_MAX_ENTRIES;
		IsoEntry* grown =
			allocate_disc_memory((size_t)capacity * sizeof(IsoEntry));
		if (grown == NULL) {
			return FAIL(
				disc,
				"Not enough memory for the folder list of the Exchange disc.");
		}
		memcpy(grown, disc->entries, (size_t)disc->count * sizeof(IsoEntry));
		free_disc_memory(disc->entries);
		disc->entries = grown;
		disc->capacity = capacity;
	}
	IsoEntry* entry = &disc->entries[disc->count];
	memset(entry, 0, sizeof *entry);
	entry->name = allocate_disc_memory(length);
	if (entry->name == NULL) {
		return FAIL(
			disc,
			"Not enough memory for the folder list of the Exchange disc.");
	}
	memcpy(entry->name, name, length);
	disc->name_bytes += length;
	entry->directory = directory;
	entry->parent = parent;
	entry->level = disc->entries[parent].level + 1;
	entry->size = directory ? 0 : (uint32_t)status->st_size;
	entry->modified = status->st_mtime;
	disc->count++;
	return 0;
}

static int scan_directory(ExchangeDisc* disc, int index) {
	if (resolve_entry_path(disc, index) != 0) {
		return -1;
	}
	const size_t length = strlen(disc->path);
	DIR* directory = opendir(disc->path);
	if (directory == NULL) {
		return FAIL(disc, "Cannot read the folder %s: %s.", relative_path(disc),
					strerror(errno));
	}
	const int first = disc->count;
	int result = 0;
	while (result == 0) {
		errno = 0;
		const struct dirent* item = readdir(directory);
		if (item == NULL) {
			if (errno != 0) {
				disc->path[length] = '\0';
				result = FAIL(disc, "Cannot read the folder %s: %s.",
							  relative_path(disc), strerror(errno));
			}
			break;
		}
		if (item->d_name[0] == '.') {
			continue;
		}
		disc->path[length] = '\0';
		struct stat status;
		result = append_path_component(disc, item->d_name);
		if (result == 0 && stat(disc->path, &status) != 0) {
			result = FAIL(disc, "Cannot read %s: %s.", relative_path(disc),
						  strerror(errno));
		}
		if (result == 0 && (disc->output == NULL ||
							!storage_same_name(disc->path, disc->output) ||
							!storage_same_path(disc->path, disc->output))) {
			result = add_entry(disc, index, item->d_name, &status);
		}
	}
	(void)closedir(directory);
	return result == 0 ? name_children(disc, first) : result;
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

static size_t identifier(const IsoEntry* entry, char* to) {
	if (entry->directory) {
		const size_t length = strlen(entry->base);
		memcpy(to, entry->base, length);
		return length;
	}
	const int length = snprintf(to, IDENTIFIER_LENGTH + 1, "%s.%s;1",
								entry->base, entry->extension);
	return length < 0 ? 0 : (size_t)length;
}

static size_t record_length(size_t identifier_length) {
	return RECORD_LENGTH - 1 + identifier_length +
		   (identifier_length % 2 == 0 ? 1 : 0);
}

static size_t directory_record(uint8_t* r, const IsoEntry* entry,
							   const char* id, size_t id_length) {
	const size_t length = record_length(id_length);
	memset(r, 0, length);
	r[0] = (uint8_t)length;
	both32(r + 2, entry->extent);
	both32(r + 10, entry->size);
	date(r + 18, entry->modified);
	r[25] = entry->directory ? 2 : 0;
	both16(r + 28, 1);
	r[32] = (uint8_t)id_length;
	memcpy(r + 33, id, id_length);
	return length;
}

static uint32_t directory_size(const ExchangeDisc* disc, int index) {
	uint32_t sectors = 1;
	size_t used = 2 * RECORD_LENGTH;
	for (int i = 1; i < disc->count; i++) {
		if (disc->entries[i].parent != index) {
			continue;
		}
		char id[IDENTIFIER_LENGTH + 1];
		const size_t length = record_length(identifier(&disc->entries[i], id));
		if (used + length > SECTOR) {
			sectors++;
			used = 0;
		}
		used += length;
	}
	return sectors * SECTOR;
}

static size_t path_record_length(const ExchangeDisc* disc, int index) {
	const size_t length = index == 0 ? 1 : strlen(disc->entries[index].base);
	return 8 + length + length % 2;
}

static int append_metadata(ExchangeDisc* disc, const uint8_t* data,
						   size_t length) {
	if (length > disc->metadata_size - disc->metadata_written) {
		return FAIL(disc, "The Exchange disc metadata exceeds its layout.");
	}
	memcpy(disc->metadata + disc->metadata_written, data, length);
	disc->metadata_written += length;
	return 0;
}

static int flush_sector(ExchangeDisc* disc) {
	const int result = append_metadata(disc, disc->sector, SECTOR);
	memset(disc->sector, 0, SECTOR);
	disc->used = 0;
	return result;
}

static int append_sector_data(ExchangeDisc* disc, const uint8_t* data,
							  size_t length) {
	while (length > 0) {
		const size_t room = SECTOR - disc->used;
		const size_t n = length < room ? length : room;
		memcpy(disc->sector + disc->used, data, n);
		disc->used += n;
		data += n;
		length -= n;
		if (disc->used == SECTOR && flush_sector(disc) != 0) {
			return -1;
		}
	}
	return 0;
}

static int pad_sector(ExchangeDisc* disc) {
	return disc->used > 0 ? flush_sector(disc) : 0;
}

static uint32_t calculate_disc_layout(ExchangeDisc* disc,
									  uint32_t* path_table_size,
									  uint32_t* path_table_sectors) {
	uint32_t size = 0;
	int number = 0;
	for (int i = 0; i < disc->count; i++) {
		if (disc->entries[i].directory) {
			disc->entries[i].number = ++number;
			size += (uint32_t)path_record_length(disc, i);
		}
	}
	*path_table_size = size;
	*path_table_sectors = (size + SECTOR - 1) / SECTOR;
	uint32_t next =
		SYSTEM_SECTORS + DESCRIPTOR_SECTORS + 2 * *path_table_sectors;
	for (int i = 0; i < disc->count; i++) {
		if (disc->entries[i].directory) {
			disc->entries[i].extent = next;
			disc->entries[i].size = directory_size(disc, i);
			next += disc->entries[i].size / SECTOR;
		}
	}
	const uint32_t metadata_sectors = next;
	for (int i = 0; i < disc->count; i++) {
		if (!disc->entries[i].directory) {
			disc->entries[i].extent = next;
			next += (disc->entries[i].size + SECTOR - 1) / SECTOR;
		}
	}
	disc->sectors = next + PADDING_SECTORS;
	return metadata_sectors;
}

static int write_descriptors(ExchangeDisc* disc, uint32_t total,
							 uint32_t path_table_size,
							 uint32_t path_table_sectors) {
	uint8_t* v = disc->sector;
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
	(void)directory_record(v + 156, &disc->entries[0], "", 1);
	memset(v + 190, ' ', 623);
	for (int i = 0; i < 4; i++) {
		memset(v + 813 + i * 17, '0', 16);
	}
	v[881] = 1;
	if (flush_sector(disc) != 0) {
		return -1;
	}
	v[0] = 255;
	memcpy(v + 1, STANDARD, sizeof STANDARD);
	v[6] = 1;
	return flush_sector(disc);
}

static int write_path_table(ExchangeDisc* disc, bool big_endian) {
	for (int i = 0; i < disc->count; i++) {
		const IsoEntry* entry = &disc->entries[i];
		if (!entry->directory) {
			continue;
		}
		uint8_t r[8 + NAME_LENGTH + 1];
		memset(r, 0, sizeof r);
		const size_t length = path_record_length(disc, i);
		r[0] = (uint8_t)(i == 0 ? 1 : strlen(entry->base));
		(big_endian ? be32 : le32)(r + 2, entry->extent);
		(big_endian ? be16 : le16)(
			r + 6, (uint32_t)disc->entries[entry->parent].number);
		if (i != 0) {
			memcpy(r + 8, entry->base, strlen(entry->base));
		}
		if (append_sector_data(disc, r, length) != 0) {
			return -1;
		}
	}
	return pad_sector(disc);
}

static int write_directories(ExchangeDisc* disc) {
	for (int d = 0; d < disc->count; d++) {
		const IsoEntry* entry = &disc->entries[d];
		if (!entry->directory) {
			continue;
		}
		uint8_t r[RECORD_LENGTH + IDENTIFIER_LENGTH + 1];
		if (append_sector_data(disc, r, directory_record(r, entry, "", 1)) !=
				0 ||
			append_sector_data(
				disc, r,
				directory_record(r, &disc->entries[entry->parent], "\1", 1)) !=
				0) {
			return -1;
		}
		for (int i = d + 1; i < disc->count; i++) {
			if (disc->entries[i].parent != d) {
				continue;
			}
			char id[IDENTIFIER_LENGTH + 1];
			const size_t length = directory_record(
				r, &disc->entries[i], id, identifier(&disc->entries[i], id));
			if ((disc->used + length > SECTOR && pad_sector(disc) != 0) ||
				append_sector_data(disc, r, length) != 0) {
				return -1;
			}
		}
		if (pad_sector(disc) != 0) {
			return -1;
		}
	}
	return 0;
}

static int prepare_metadata(ExchangeDisc* disc) {
	uint32_t path_table_size = 0;
	uint32_t path_table_sectors = 0;
	const uint32_t metadata_sectors =
		calculate_disc_layout(disc, &path_table_size, &path_table_sectors);
	if (metadata_sectors != 0 && SIZE_MAX / metadata_sectors < SECTOR) {
		return FAIL(disc, "The Exchange disc metadata is too large.");
	}
	disc->metadata_size = (size_t)(metadata_sectors - SYSTEM_SECTORS) * SECTOR;
	if (disc->metadata_size > EXCHANGE_METADATA_BYTES) {
		return FAIL(disc,
					"The Exchange disc metadata needs %zu bytes, more than the "
					"%zu an Exchange disc can hold.",
					disc->metadata_size, (size_t)EXCHANGE_METADATA_BYTES);
	}
	disc->metadata = allocate_disc_memory(disc->metadata_size);
	if (disc->metadata == NULL) {
		return FAIL(disc, "Not enough memory for the Exchange disc metadata.");
	}
	return write_descriptors(disc, disc->sectors, path_table_size,
							 path_table_sectors) != 0 ||
				   write_path_table(disc, false) != 0 ||
				   write_path_table(disc, true) != 0 ||
				   write_directories(disc) != 0
			   ? -1
			   : 0;
}

static int scan_source_tree(ExchangeDisc* disc, const char* folder) {
	struct stat status;
	if (stat(folder, &status) != 0 || !S_ISDIR(status.st_mode)) {
		return FAIL(disc, "%s is not a folder.", folder);
	}
	disc->capacity = INITIAL_ENTRIES;
	disc->directories = 1;
	disc->entries =
		allocate_disc_memory((size_t)disc->capacity * sizeof(IsoEntry));
	if (disc->entries == NULL) {
		return FAIL(
			disc,
			"Not enough memory for the folder list of the Exchange disc.");
	}
	memset(disc->entries, 0, sizeof(IsoEntry));
	disc->count = 1;
	disc->entries[0].directory = true;
	disc->entries[0].level = 1;
	disc->entries[0].modified = status.st_mtime;
	for (int i = 0; i < disc->count; i++) {
		if (disc->entries[i].directory && scan_directory(disc, i) != 0) {
			return -1;
		}
	}
	return 0;
}

static void close_input(ExchangeDisc* disc) {
	if (disc->input >= 0) {
		(void)close(disc->input);
		disc->input = -1;
	}
}

static int open_input(ExchangeDisc* disc, int index) {
	if (disc->input >= 0 && disc->input_entry == index) {
		return 0;
	}
	close_input(disc);
	if (resolve_entry_path(disc, index) != 0) {
		errno = ENAMETOOLONG;
		return -1;
	}
	disc->input = open(disc->path, O_RDONLY);
	disc->input_entry = index;
	return disc->input >= 0 ? 0 : -1;
}

void exchange_disc_close(ExchangeDisc* disc) {
	if (disc == NULL) {
		return;
	}
	for (int i = 0; i < disc->count; i++) {
		free_disc_memory(disc->entries[i].name);
	}
	free_disc_memory(disc->entries);
	free_disc_memory(disc->metadata);
	free_disc_memory(disc->ahead_memory);
	close_input(disc);
	storage_release(disc->hold);
	free(disc);
}

static void prepare_ahead(ExchangeDisc* disc) {
	disc->ahead_memory =
		allocate_disc_memory(EXCHANGE_AHEAD_BYTES + EXCHANGE_AHEAD_ALIGN);
	if (disc->ahead_memory != NULL) {
		disc->ahead = disc->ahead_memory + EXCHANGE_AHEAD_ALIGN -
					  (uintptr_t)disc->ahead_memory % EXCHANGE_AHEAD_ALIGN;
	}
}

static ExchangeDisc* open_disc(const char* folder, const char* output,
							   char* error, size_t error_size) {
	if (error != NULL && error_size > 0) {
		error[0] = '\0';
	}
	ExchangeDisc* disc = calloc(1, sizeof *disc);
	if (disc == NULL) {
		if (error != NULL && error_size > 0) {
			(void)snprintf(error, error_size,
						   "Not enough memory to build the Exchange disc.");
		}
		return NULL;
	}
	disc->input = -1;
	disc->error = error;
	disc->error_size = error != NULL ? error_size : 0;
	if (folder == NULL || strlen(folder) >= PATH_LENGTH) {
		(void)FAIL(disc, "The path of the folder is too long.");
		exchange_disc_close(disc);
		return NULL;
	}
	size_t length = strlen(folder);
	while (length > 1 && folder[length - 1] == '/') {
		length--;
	}
	memcpy(disc->path, folder, length);
	disc->root_length = (length == 1 && folder[0] == '/') ? 0 : length;
	struct stat status;
	int result = 0;
	if (stat(folder, &status) != 0 || !S_ISDIR(status.st_mode)) {
		result = FAIL(disc, "%s is not a folder.", folder);
	} else if (output != NULL) {
		disc->output = output;
	} else {
		disc->hold = storage_hold(folder);
		if (disc->hold == NULL) {
			result = FAIL(disc, "Cannot hold the folder %s: %s.", folder,
						  strerror(errno));
		}
	}
	if (result == 0) {
		result = scan_source_tree(disc, folder);
	}
	if (result == 0) {
		result = prepare_metadata(disc);
	}
	if (result != 0) {
		exchange_disc_close(disc);
		return NULL;
	}
	prepare_ahead(disc);
	disc->error = NULL;
	disc->error_size = 0;
	return disc;
}

ExchangeDisc* exchange_disc_open(const char* folder, char* error,
								 size_t error_size) {
	return open_disc(folder, NULL, error, error_size);
}

uint32_t exchange_disc_sectors(const ExchangeDisc* disc) {
	return disc->sectors;
}

static int read_input(ExchangeDisc* disc, uint32_t offset, uint8_t* data,
					  size_t wanted) {
	const int input = disc->input;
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
	if (result != 0) {
		const int saved = errno;
		close_input(disc);
		errno = saved;
	}
	return result;
}

static int read_ahead(ExchangeDisc* disc, uint32_t sector, uint32_t offset,
					  uint32_t remaining) {
	const size_t wanted =
		remaining < EXCHANGE_AHEAD_BYTES ? remaining : EXCHANGE_AHEAD_BYTES;
	disc->ahead_count = 0;
	if (read_input(disc, offset, disc->ahead, wanted) != 0) {
		return -1;
	}
	memset(disc->ahead + wanted, 0, EXCHANGE_AHEAD_BYTES - wanted);
	disc->ahead_sector = sector;
	disc->ahead_count = (uint32_t)((wanted + SECTOR - 1) / SECTOR);
	return 0;
}

static int read_sector(ExchangeDisc* disc, uint32_t sector, uint8_t* data) {
	const bool sequential = sector == disc->next_sector;
	disc->next_sector = sector + 1;
	if (sector >= disc->ahead_sector &&
		sector - disc->ahead_sector < disc->ahead_count) {
		memcpy(data,
			   disc->ahead + (size_t)(sector - disc->ahead_sector) * SECTOR,
			   SECTOR);
		return 0;
	}
	memset(data, 0, SECTOR);
	if (sector < SYSTEM_SECTORS) {
		return 0;
	}
	const uint32_t metadata_sector = sector - SYSTEM_SECTORS;
	if (metadata_sector < disc->metadata_size / SECTOR) {
		memcpy(data, disc->metadata + (size_t)metadata_sector * SECTOR, SECTOR);
		return 0;
	}
	for (int i = 1; i < disc->count; i++) {
		const IsoEntry* entry = &disc->entries[i];
		if (entry->directory || sector < entry->extent ||
			sector - entry->extent >= (entry->size + SECTOR - 1) / SECTOR) {
			continue;
		}
		if (open_input(disc, i) != 0) {
			return -1;
		}
		const uint32_t offset = (sector - entry->extent) * SECTOR;
		const uint32_t remaining = entry->size - offset;
		if (disc->ahead == NULL || !sequential) {
			return read_input(disc, offset, data,
							  remaining < SECTOR ? remaining : SECTOR);
		}
		if (read_ahead(disc, sector, offset, remaining) != 0) {
			return -1;
		}
		memcpy(data, disc->ahead, SECTOR);
		return 0;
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
	ExchangeDisc* disc = open_disc(folder, iso_path, error, error_size);
	int result = disc != NULL ? 0 : -1;
	for (uint32_t sector = 0;
		 disc != NULL && sector < disc->sectors && result == 0; sector++) {
		result = exchange_disc_read(disc, sector, disc->sector, 1);
		size_t done = 0;
		while (result == 0 && done < SECTOR) {
			const ssize_t written =
				write(output, disc->sector + done, SECTOR - done);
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
		if (disc != NULL && error != NULL && error_size > 0) {
			(void)snprintf(error, error_size,
						   "Cannot write the disc image %s: %s.", iso_path,
						   strerror(errno));
		}
		(void)unlink(iso_path);
	}
	exchange_disc_close(disc);
	return result;
}
