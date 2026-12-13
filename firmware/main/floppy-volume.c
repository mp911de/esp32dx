#include "floppy-volume.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "diskview.h"
#include "shortname.h"
#include "storage-io.h"

enum {
	SECTOR = 512,
	SECTORS = 2880,
	BYTES = SECTOR * SECTORS,
	FAT_SECTORS = 9,
	ROOT = 1 + 2 * FAT_SECTORS,
	FILES = 224,
	ENTRY = 32,
	CLUSTERS = SECTORS - ROOT - FILES * ENTRY / SECTOR,
	NAME = 13,
	BUFFER = 4096,
};

typedef struct {
	char names[FILES][NAME];
	size_t count;
} Folder;

static const uint8_t layout[25] = {
	0,    2,           1, 1,  0, 2, FILES, 0, SECTORS & 255, SECTORS >> 8,
	0xf0, FAT_SECTORS, 0, 18, 0, 2};

static const uint8_t signature[] = {0xf0, 0xff, 0xff};

static bool fail(char* error, size_t capacity, const char* reason) {
	(void)snprintf(error, capacity, "%s", reason);
	return false;
}

static bool details(const char* path, struct stat* info) {
#if !defined(ESP_PLATFORM) || defined(CONFIG_IDF_TARGET_LINUX)
	storage_lock();
	const int result = lstat(path, info);
	storage_unlock();
	if (result == 0 && (S_ISLNK(info->st_mode) ||
						(S_ISREG(info->st_mode) && info->st_nlink != 1))) {
		errno = EINVAL;
		return false;
	}
	return result == 0;
#else
	return stat(path, info) == 0;
#endif
}

static char* child(const char* folder, const char* name) {
	size_t length = strlen(folder) + strlen(name) + 2;
	char* path = malloc(length);
	if (path) {
		(void)snprintf(path, length, "%s/%s", folder, name);
	}
	return path;
}

static bool allowed(unsigned char c) {
	return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		   (c && strchr("!#$%&'()-@^_`{}~", c));
}

static bool supported(const char* name) {
	static const shortname_medium medium = {allowed, true};
	char upper[NAME];
	size_t length = strlen(name);
	if (length >= NAME) {
		return false;
	}
	for (size_t i = 0; i <= length; i++) {
		upper[i] = (char)toupper((unsigned char)name[i]);
	}
	shortname key;
	return shortname_exact(&medium, upper, length, false, &key) &&
		   strcmp(upper, "ESP386.TMP") && strcmp(upper, "ESP386.BAK");
}

static const char* lookup(const Folder* folder, const char* name) {
	for (size_t i = 0; i < folder->count; i++) {
		if (!strcasecmp(folder->names[i], name)) {
			return folder->names[i];
		}
	}
	return NULL;
}

static bool scan(const char* folder, Folder* files, char* error,
				 size_t capacity) {
	struct stat info;
	if (!details(folder, &info) || !S_ISDIR(info.st_mode)) {
		return fail(error, capacity, "Expected a floppy folder.");
	}
	DIR* dir = opendir(folder);
	if (!dir) {
		return fail(error, capacity, "Cannot open the floppy folder.");
	}
	size_t available = CLUSTERS;
	bool ok = false;
	for (;;) {
		errno = 0;
		struct dirent* item = readdir(dir);
		if (!item) {
			ok = errno == 0;
			if (!ok) {
				fail(error, capacity, "Cannot read the floppy folder.");
			}
			break;
		}
		const char* name = item->d_name;
		if (!strcmp(name, ".") || !strcmp(name, "..")) {
			continue;
		}
		char* path = child(folder, name);
		bool regular = path && details(path, &info) && S_ISREG(info.st_mode);
		free(path);
		if (!regular || !supported(name) || lookup(files, name)) {
			(void)snprintf(error, capacity,
						   "Expected unique DOS 8.3 files. Check %s.", name);
			break;
		}
		if (files->count >= FILES ||
			(uint64_t)info.st_size > (uint64_t)available * SECTOR) {
			fail(error, capacity,
				 "Folder exceeds 224 entries or 1.44 MB floppy capacity.");
			break;
		}
		available -= ((size_t)info.st_size + SECTOR - 1) / SECTOR;
		memcpy(files->names[files->count++], name, strlen(name) + 1);
	}
	if (closedir(dir) != 0 && ok) {
		return fail(error, capacity, "Cannot close the floppy folder.");
	}
	return ok;
}

static int create(const char* path) {
	return open(path, O_RDWR | O_CREAT | O_EXCL, 0644);
}

static int read_at(void* context, uint64_t offset, void* data, size_t length) {
	int fd = *(int*)context;
	return lseek(fd, (off_t)offset, SEEK_SET) != (off_t)offset ||
		   read(fd, data, length) != (ssize_t)length;
}

static int write_at(void* context, uint64_t offset, const void* data,
					size_t length) {
	int fd = *(int*)context;
	return lseek(fd, (off_t)offset, SEEK_SET) != (off_t)offset ||
		   write(fd, data, length) != (ssize_t)length;
}

static int receive(void* context, const void* data, size_t length) {
	return write(*(int*)context, data, length) != (ssize_t)length;
}

static int supply(void* context, void* data, size_t length, size_t* got) {
	ssize_t n = read(*(int*)context, data, length);
	if (n < 0) {
		return -1;
	}
	*got = (size_t)n;
	return 0;
}

static bool format(int fd) {
	static const uint8_t blank[BUFFER];
	uint8_t boot[SECTOR] =
		"\xeb\x3c\x90"
		"EDX     ";
	memcpy(boot + 11, layout, sizeof(layout));
	boot[38] = 0x29;
	memcpy(boot + 43, "NO NAME    FAT12   ", sizeof("NO NAME    FAT12   "));
	boot[510] = 0x55;
	boot[511] = 0xaa;
	for (size_t offset = 0; offset < BYTES; offset += BUFFER) {
		if (write(fd, blank, BUFFER) != BUFFER) {
			return false;
		}
	}
	return !write_at(&fd, 0, boot, SECTOR) &&
		   !write_at(&fd, SECTOR, signature, sizeof(signature)) &&
		   !write_at(&fd, (1ULL + FAT_SECTORS) * SECTOR, signature,
					 sizeof(signature));
}

static bool pack_file(diskview* view, const char* path, const char* name,
					  char* error, size_t capacity) {
	struct stat info;
	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		return fail(error, capacity, "Cannot open a floppy source file.");
	}
	char stored[DISKVIEW_NAME];
	bool ok = fstat(fd, &info) == 0 && S_ISREG(info.st_mode);
	if (ok) {
		ok = diskview_write(view, name, info.st_mtime, supply, &fd, stored,
							error, capacity) == 0;
		if (ok && strcasecmp(name, stored)) {
			ok = fail(error, capacity,
					  "The floppy filename requires DOS name mapping.");
		}
	} else {
		fail(error, capacity, "Cannot read a floppy source file.");
	}
	if (close(fd) != 0 && ok) {
		return fail(error, capacity, "Cannot close a floppy source file.");
	}
	return ok;
}

static bool copy_file(const char* source, const char* stage, char* error,
					  size_t capacity) {
	struct stat info;
	if (!details(source, &info) || !S_ISREG(info.st_mode)) {
		return fail(error, capacity, "Expected a regular floppy source file.");
	}
	int in = open(source, O_RDONLY);
	if (in < 0) {
		return fail(error, capacity, "Cannot open a floppy source file.");
	}
	int out = create(stage);
	void* data = malloc(BUFFER);
	bool ok = out >= 0 && data;
	off_t remaining = info.st_size;
	while (ok && remaining > 0) {
		size_t length = remaining > BUFFER ? BUFFER : (size_t)remaining;
		ok = read(in, data, length) == (ssize_t)length &&
			 !receive(&out, data, length);
		remaining -= (off_t)length;
	}
	free(data);
	ok = close(in) == 0 && ok;
	if (out >= 0) {
		ok = close(out) == 0 && ok;
		if (!ok) {
			(void)unlink(stage);
		}
	}
	return ok || fail(error, capacity, "Cannot copy the floppy file.");
}

static bool populate(const char* folder, const char* stage, const Folder* files,
					 diskview* view, char* error, size_t capacity) {
	for (size_t i = 0; i < files->count; i++) {
		const char* name = files->names[i];
		char* path = child(folder, name);
		char* dest = view ? NULL : child(stage, name);
		bool ok = false;
		if (!path || (!view && !dest)) {
			fail(error, capacity, "Not enough memory to copy a floppy file.");
		} else if (view) {
			ok = pack_file(view, path, name, error, capacity);
		} else {
			ok = copy_file(path, dest, error, capacity);
		}
		free(dest);
		free(path);
		if (!ok) {
			return false;
		}
	}
	return true;
}

bool floppy_copy(const char* source, const char* stage, bool directory,
				 char* error, size_t capacity) {
	if (!directory) {
		return copy_file(source, stage, error, capacity);
	}
	Folder* files = calloc(1, sizeof(*files));
	if (!files) {
		return fail(error, capacity, "Not enough memory for a floppy folder.");
	}
	bool ok = scan(source, files, error, capacity);
	if (ok && mkdir(stage, 0755)) {
		ok = fail(error, capacity, "Cannot create a staged floppy folder.");
	}
	if (ok && !populate(source, stage, files, NULL, error, capacity)) {
		(void)floppy_remove(stage);
		ok = false;
	}
	free(files);
	return ok;
}

bool floppy_pack(const char* folder, const char* image, char* error,
				 size_t capacity) {
	Folder* files = calloc(1, sizeof(*files));
	if (!files) {
		return fail(error, capacity, "Not enough memory for a floppy folder.");
	}
	bool ok = scan(folder, files, error, capacity);
	if (ok) {
		int fd = create(image);
		if (fd < 0 || !format(fd)) {
			ok = fail(error, capacity, "Cannot create a FAT12 floppy.");
		} else {
			diskview* view =
				diskview_open(read_at, write_at, &fd, BYTES, error, capacity);
			ok = view && populate(folder, NULL, files, view, error, capacity);
			diskview_close(view);
		}
		if (fd >= 0) {
			if (close(fd) && ok) {
				ok = fail(error, capacity, "Cannot close the FAT12 floppy.");
			}
			if (!ok) {
				(void)unlink(image);
			}
		}
	}
	free(files);
	return ok;
}

typedef struct {
	uint8_t fat[FAT_SECTORS * SECTOR];
	uint8_t used[(CLUSTERS + 7) / 8];
	uint8_t block[SECTOR];
} Check;

static unsigned link_at(const Check* check, unsigned cluster) {
	const uint8_t* pair = check->fat + cluster + cluster / 2;
	unsigned value = pair[0] | ((unsigned)pair[1] << 8);
	return cluster & 1 ? value >> 4 : value & 0xfff;
}

static bool chain(Check* check, const uint8_t* entry) {
	unsigned cluster = entry[26] | ((unsigned)entry[27] << 8);
	uint32_t size = entry[28] | ((uint32_t)entry[29] << 8) |
					((uint32_t)entry[30] << 16) | ((uint32_t)entry[31] << 24);
	if (!size) {
		return cluster == 0;
	}
	while (size) {
		if (cluster < 2 || cluster >= CLUSTERS + 2) {
			return false;
		}
		unsigned index = cluster - 2;
		uint8_t bit = (uint8_t)(1U << (index % 8));
		if (check->used[index / 8] & bit) {
			return false;
		}
		check->used[index / 8] |= bit;
		cluster = link_at(check, cluster);
		size -= size > SECTOR ? SECTOR : size;
	}
	return cluster >= 0xff8;
}

static bool check_volume(int fd, Check* check) {
	struct stat info;
	uint8_t* block = check->block;
	if (fstat(fd, &info) || info.st_size != BYTES ||
		read_at(&fd, 0, block, SECTOR) ||
		memcmp(block + 11, layout, sizeof(layout)) || block[510] != 0x55 ||
		block[511] != 0xaa ||
		read_at(&fd, SECTOR, check->fat, sizeof(check->fat)) ||
		memcmp(check->fat, signature, sizeof(signature))) {
		return false;
	}
	for (unsigned i = 0; i < FAT_SECTORS; i++) {
		if (read_at(&fd, (1ULL + FAT_SECTORS + i) * SECTOR, block, SECTOR) ||
			memcmp(block, check->fat + i * SECTOR, SECTOR)) {
			return false;
		}
	}
	for (unsigned i = 0; i < FILES; i++) {
		unsigned offset = i * ENTRY;
		if (offset % SECTOR == 0 &&
			read_at(&fd, ROOT * SECTOR + offset, block, SECTOR)) {
			return false;
		}
		const uint8_t* entry = block + offset % SECTOR;
		if (!entry[0]) {
			break;
		}
		if (entry[0] == 0xe5 || entry[11] == 8) {
			continue;
		}
		if (entry[0] == '.' ||
			(entry[11] & ~(DISKVIEW_ARCHIVE | DISKVIEW_READ_ONLY |
						   DISKVIEW_HIDDEN | DISKVIEW_SYSTEM)) ||
			!chain(check, entry)) {
			return false;
		}
	}
	for (unsigned i = 0; i < CLUSTERS; i++) {
		if (!(check->used[i / 8] & (1U << (i % 8))) && link_at(check, i + 2)) {
			return false;
		}
	}
	return true;
}

static int collect(void* context, const diskview_entry* entry) {
	Folder* files = context;
	if (files->count >= FILES || !supported(entry->name) ||
		lookup(files, entry->name)) {
		return -1;
	}
	memcpy(files->names[files->count++], entry->name, strlen(entry->name) + 1);
	return 0;
}

static bool export_files(diskview* view, const Folder* original,
						 const char* stage, char* error, size_t capacity) {
	Folder* files = calloc(1, sizeof(*files));
	if (!files) {
		return fail(error, capacity, "Not enough memory to save the floppy.");
	}
	bool ok = diskview_list(view, "", collect, files, error, capacity) == 0;
	for (size_t i = 0; ok && i < files->count; i++) {
		const char* name = files->names[i];
		const char* prior = lookup(original, name);
		char* path = child(stage, prior ? prior : name);
		int fd = path ? create(path) : -1;
		free(path);
		if (fd < 0) {
			ok = fail(error, capacity, "Cannot create a staged floppy file.");
		} else {
			ok = diskview_read(view, name, 0, receive, &fd, error, capacity) ==
				 0;
			if (close(fd) && ok) {
				ok =
					fail(error, capacity, "Cannot close a staged floppy file.");
			}
		}
	}
	free(files);
	return ok;
}

bool floppy_unpack(const char* image, const char* original, const char* stage,
				   char* error, size_t capacity) {
	int fd = open(image, O_RDONLY);
	if (fd < 0) {
		return fail(error, capacity, "Cannot read the dirty floppy.");
	}
	Check* check = calloc(1, sizeof(*check));
	bool ok = check && check_volume(fd, check);
	free(check);
	if (!ok) {
		fail(error, capacity,
			 "Cannot validate the FAT12 floppy. Check the files and run "
			 "CHKDSK.");
	}
	Folder* files = calloc(1, sizeof(*files));
	if (!files) {
		ok = fail(error, capacity, "Not enough memory to save the floppy.");
	}
	bool created = false;
	if (ok && scan(original, files, error, capacity)) {
		diskview* view =
			diskview_open(read_at, NULL, &fd, BYTES, error, capacity);
		ok = view != NULL;
		if (view) {
			created = mkdir(stage, 0755) == 0;
			ok = created ? export_files(view, files, stage, error, capacity)
						 : fail(error, capacity,
								"Cannot create the write-back folder.");
			diskview_close(view);
		}
	} else {
		ok = false;
	}
	free(files);
	if (close(fd) && ok) {
		ok = fail(error, capacity, "Cannot close the dirty floppy.");
	}
	if (!ok && created) {
		(void)floppy_remove(stage);
	}
	return ok;
}

bool floppy_remove(const char* path) {
	struct stat info;
	if (!details(path, &info)) {
		return errno == ENOENT;
	}
	if (S_ISREG(info.st_mode)) {
		return unlink(path) == 0;
	}
	if (!S_ISDIR(info.st_mode)) {
		return false;
	}
	DIR* dir = opendir(path);
	if (!dir) {
		return false;
	}
	bool ok = false;
	for (;;) {
		errno = 0;
		struct dirent* item = readdir(dir);
		if (!item) {
			ok = errno == 0;
			break;
		}
		if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) {
			continue;
		}
		char* file = child(path, item->d_name);
		bool removed = file && details(file, &info) && S_ISREG(info.st_mode) &&
					   unlink(file) == 0;
		free(file);
		if (!removed) {
			break;
		}
	}
	return closedir(dir) == 0 && ok && rmdir(path) == 0;
}
