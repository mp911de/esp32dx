#include "floppy-image.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "fat-volume.h"
#include "shortname.h"
#include "staging.h"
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
	HEAD = (ROOT + FILES * ENTRY / SECTOR) * SECTOR,
};

typedef struct {
	char names[FILES][NAME];
	size_t count;
} FloppyFolder;

typedef struct {
	int fd;
	uint8_t head[HEAD];
} FloppyImage;

static const uint8_t layout[25] = {
	0,    2,           1, 1,  0, 2, FILES, 0, SECTORS & 255, SECTORS >> 8,
	0xf0, FAT_SECTORS, 0, 18, 0, 2};

static const uint8_t signature[] = {0xf0, 0xff, 0xff};

static bool valid_dos_character(unsigned char c) {
	return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		   (c && strchr("!#$%&'()-@^_`{}~", c));
}

static bool valid_floppy_name(const char* name) {
	static const shortname_medium medium = {valid_dos_character, true};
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

static const char* find_original_name(const FloppyFolder* folder,
									  const char* name) {
	for (size_t i = 0; i < folder->count; i++) {
		if (!strcasecmp(folder->names[i], name)) {
			return folder->names[i];
		}
	}
	return NULL;
}

static const char* scan_floppy_folder(const char* folder, FloppyFolder* files,
									  FloppyDetail* detail) {
	struct stat info;
	if (!storage_stat_source(folder, &info) || !S_ISDIR(info.st_mode)) {
		return "Expected a floppy folder.";
	}
	DIR* dir = opendir(folder);
	if (!dir) {
		return "Cannot open the floppy folder.";
	}
	size_t available = CLUSTERS;
	const char* error = NULL;
	for (;;) {
		const char* name = storage_next_entry_name(dir);
		if (!name) {
			if (errno) {
				error = "Cannot read the floppy folder.";
			}
			break;
		}
		char* path = storage_child_path(folder, name);
		bool regular =
			path && storage_stat_source(path, &info) && S_ISREG(info.st_mode);
		free(path);
		if (!regular || !valid_floppy_name(name) ||
			find_original_name(files, name)) {
			error = detail->text;
			(void)snprintf(detail->text, sizeof(detail->text),
						   "Expected unique DOS 8.3 files. Check %s.", name);
			break;
		}
		if (files->count >= FILES ||
			(uint64_t)info.st_size > (uint64_t)available * SECTOR) {
			error = "Folder exceeds 224 entries or 1.44 MB floppy capacity.";
			break;
		}
		available -= ((size_t)info.st_size + SECTOR - 1) / SECTOR;
		memcpy(files->names[files->count++], name, strlen(name) + 1);
	}
	if (closedir(dir) != 0 && !error) {
		return "Cannot close the floppy folder.";
	}
	return error;
}

static int create_new_file(const char* path) {
	return open(path, O_RDWR | O_CREAT | O_EXCL, 0644);
}

static int read_at(void* context, uint64_t offset, void* data, size_t length) {
	const int fd = *(int*)context;
	return lseek(fd, (off_t)offset, SEEK_SET) != (off_t)offset ||
		   read(fd, data, length) != (ssize_t)length;
}

static int read_image(void* context, uint64_t offset, void* data,
					  size_t length) {
	const FloppyImage* image = context;
	if (offset < HEAD) {
		const size_t kept = (size_t)(HEAD - offset);
		const size_t part = length < kept ? length : kept;
		memcpy(data, image->head + offset, part);
		data = (uint8_t*)data + part;
		offset += part;
		length -= part;
	}
	return length != 0 &&
		   (lseek(image->fd, (off_t)offset, SEEK_SET) != (off_t)offset ||
			read(image->fd, data, length) != (ssize_t)length);
}

static int write_image(void* context, uint64_t offset, const void* data,
					   size_t length) {
	FloppyImage* image = context;
	if (offset < HEAD) {
		const size_t kept = (size_t)(HEAD - offset);
		const size_t part = length < kept ? length : kept;
		memcpy(image->head + offset, data, part);
		data = (const uint8_t*)data + part;
		offset += part;
		length -= part;
	}
	return length != 0 &&
		   (lseek(image->fd, (off_t)offset, SEEK_SET) != (off_t)offset ||
			write(image->fd, data, length) != (ssize_t)length);
}

static int write_file_chunk(void* context, const void* data, size_t length) {
	return write(*(int*)context, data, length) != (ssize_t)length;
}

static int read_file_chunk(void* context, void* data, size_t length,
						   size_t* got) {
	ssize_t n = read(*(int*)context, data, length);
	if (n < 0) {
		return -1;
	}
	*got = (size_t)n;
	return 0;
}

static bool write_head(const FloppyImage* image) {
	if (lseek(image->fd, 0, SEEK_SET) != 0) {
		return false;
	}
	size_t done = 0;
	while (done < HEAD) {
		const ssize_t written =
			write(image->fd, image->head + done, HEAD - done);
		if (written <= 0) {
			return false;
		}
		done += (size_t)written;
	}
	return true;
}

static bool format_fat12(FloppyImage* image) {
	static const uint8_t blank[4096];
	uint8_t boot[SECTOR] =
		"\xeb\x3c\x90"
		"EDX     ";
	memcpy(boot + 11, layout, sizeof(layout));
	boot[38] = 0x29;
	memcpy(boot + 43, "NO NAME    FAT12   ", sizeof("NO NAME    FAT12   "));
	boot[510] = 0x55;
	boot[511] = 0xaa;
	for (size_t offset = 0; offset < BYTES; offset += sizeof(blank)) {
		if (write(image->fd, blank, sizeof(blank)) != sizeof(blank)) {
			return false;
		}
	}
	return !write_image(image, 0, boot, SECTOR) &&
		   !write_image(image, SECTOR, signature, sizeof(signature)) &&
		   !write_image(image, (1ULL + FAT_SECTORS) * SECTOR, signature,
						sizeof(signature));
}

static const char* pack_file(diskview* view, const char* path, const char* name,
							 FloppyDetail* detail) {
	struct stat info;
	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		return "Cannot open a floppy source file.";
	}
	char stored[DISKVIEW_NAME];
	const char* error = NULL;
	if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
		error = "Cannot read a floppy source file.";
	} else if (diskview_write(view, name, info.st_mtime, false, read_file_chunk,
							  &fd, stored, detail->text,
							  sizeof(detail->text)) != 0) {
		error = detail->text;
	} else if (strcasecmp(name, stored)) {
		error = "The floppy filename requires DOS name mapping.";
	}
	if (close(fd) != 0 && !error) {
		return "Cannot close a floppy source file.";
	}
	return error;
}

static const char* stage_floppy_file(const char* source, const char* stage) {
	static const char* const messages[] = {
		[STAGE_COPIED] = NULL,
		[STAGE_INVALID_SOURCE] = "Expected a regular floppy source file.",
		[STAGE_OPEN_FAILED] = "Cannot open a floppy source file.",
		[STAGE_COPY_FAILED] = "Cannot copy the floppy file.",
	};
	return messages[storage_stage_file(source, stage)];
}

static const char* populate(const char* folder, const char* stage,
							const FloppyFolder* files, diskview* view,
							FloppyDetail* detail) {
	for (size_t i = 0; i < files->count; i++) {
		const char* name = files->names[i];
		char* path = storage_child_path(folder, name);
		char* dest = view ? NULL : storage_child_path(stage, name);
		const char* error = NULL;
		if (!path || (!view && !dest)) {
			error = "Not enough memory to copy a floppy file.";
		} else if (view) {
			error = pack_file(view, path, name, detail);
		} else {
			error = stage_floppy_file(path, dest);
		}
		free(dest);
		free(path);
		if (error) {
			return error;
		}
	}
	return NULL;
}

const char* floppy_copy(const char* source, const char* stage, bool directory,
						FloppyDetail* detail) {
	if (!directory) {
		return stage_floppy_file(source, stage);
	}
	FloppyFolder* files = calloc(1, sizeof(*files));
	if (!files) {
		return "Not enough memory for a floppy folder.";
	}
	const char* error = scan_floppy_folder(source, files, detail);
	if (!error) {
		if (mkdir(stage, 0755)) {
			error = "Cannot create a staged floppy folder.";
		} else {
			error = populate(source, stage, files, NULL, detail);
			if (error) {
				(void)storage_remove_stage(stage);
			}
		}
	}
	free(files);
	return error;
}

const char* floppy_pack(const char* folder, const char* image,
						FloppyDetail* detail) {
	FloppyFolder* files = calloc(1, sizeof(*files));
	if (!files) {
		return "Not enough memory for a floppy folder.";
	}
	const char* error = scan_floppy_folder(folder, files, detail);
	if (!error) {
		FloppyImage* made = calloc(1, sizeof(*made));
		int fd = made ? create_new_file(image) : -1;
		if (made) {
			made->fd = fd;
		}
		if (fd < 0 || !format_fat12(made)) {
			error = "Cannot create a FAT12 floppy.";
		} else {
			diskview* view = diskview_open(read_image, write_image, made, BYTES,
										   detail->text, sizeof(detail->text));
			error = view ? populate(folder, NULL, files, view, detail)
						 : detail->text;
			diskview_close(view);
			if (!error && !write_head(made)) {
				error = "Cannot write the FAT12 floppy.";
			}
		}
		free(made);
		if (fd >= 0) {
			if (close(fd) && !error) {
				error = "Cannot close the FAT12 floppy.";
			}
			if (error) {
				(void)unlink(image);
			}
		}
	}
	free(files);
	return error;
}

typedef struct {
	uint8_t fat[FAT_SECTORS * SECTOR];
	uint8_t used[(CLUSTERS + 7) / 8];
	uint8_t block[SECTOR];
} Fat12Validation;

static unsigned fat12_next_cluster(const Fat12Validation* check,
								   unsigned cluster) {
	const uint8_t* pair = check->fat + cluster + cluster / 2;
	unsigned value = pair[0] | ((unsigned)pair[1] << 8);
	return cluster & 1 ? value >> 4 : value & 0xfff;
}

static bool validate_cluster_chain(Fat12Validation* check,
								   const uint8_t* entry) {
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
		cluster = fat12_next_cluster(check, cluster);
		size -= size > SECTOR ? SECTOR : size;
	}
	return cluster >= 0xff8;
}

static bool validate_fat12_volume(int fd, Fat12Validation* check) {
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
			!validate_cluster_chain(check, entry)) {
			return false;
		}
	}
	for (unsigned i = 0; i < CLUSTERS; i++) {
		if (!(check->used[i / 8] & (1U << (i % 8))) &&
			fat12_next_cluster(check, i + 2)) {
			return false;
		}
	}
	return true;
}

static int collect_file_name(void* context, const diskview_entry* entry) {
	FloppyFolder* files = context;
	if (files->count >= FILES || !valid_floppy_name(entry->name) ||
		find_original_name(files, entry->name)) {
		return -1;
	}
	memcpy(files->names[files->count++], entry->name, strlen(entry->name) + 1);
	return 0;
}

static const char* export_files(diskview* view, const FloppyFolder* original,
								const char* stage, FloppyDetail* detail) {
	FloppyFolder* files = calloc(1, sizeof(*files));
	if (!files) {
		return "Not enough memory to save the floppy.";
	}
	const char* error = diskview_list(view, "", collect_file_name, files,
									  detail->text, sizeof(detail->text)) == 0
							? NULL
							: detail->text;
	for (size_t i = 0; !error && i < files->count; i++) {
		const char* name = files->names[i];
		const char* prior = find_original_name(original, name);
		char* path = storage_child_path(stage, prior ? prior : name);
		int fd = path ? create_new_file(path) : -1;
		free(path);
		if (fd < 0) {
			error = "Cannot create a staged floppy file.";
			break;
		}
		if (diskview_read(view, name, 0, write_file_chunk, &fd, detail->text,
						  sizeof(detail->text)) != 0) {
			error = detail->text;
		}
		if (close(fd) && !error) {
			error = "Cannot close a staged floppy file.";
		}
	}
	free(files);
	return error;
}

const char* floppy_unpack(const char* image, const char* original,
						  const char* stage, FloppyDetail* detail) {
	int fd = open(image, O_RDONLY);
	if (fd < 0) {
		return "Cannot read the dirty floppy.";
	}
	Fat12Validation* check = calloc(1, sizeof(*check));
	bool valid = check && validate_fat12_volume(fd, check);
	free(check);
	FloppyFolder* files = valid ? calloc(1, sizeof(*files)) : NULL;
	const char* error = NULL;
	if (!valid) {
		error =
			"Cannot validate the FAT12 floppy. Check the files and run CHKDSK.";
	} else if (!files) {
		error = "Not enough memory to save the floppy.";
	} else {
		error = scan_floppy_folder(original, files, detail);
	}
	bool created = false;
	if (!error) {
		diskview* view = diskview_open(read_at, NULL, &fd, BYTES, detail->text,
									   sizeof(detail->text));
		if (!view) {
			error = detail->text;
		} else {
			created = mkdir(stage, 0755) == 0;
			error = created ? export_files(view, files, stage, detail)
							: "Cannot create the write-back folder.";
			diskview_close(view);
		}
	}
	free(files);
	if (close(fd) && !error) {
		error = "Cannot close the dirty floppy.";
	}
	if (error && created) {
		(void)storage_remove_stage(stage);
	}
	return error;
}
