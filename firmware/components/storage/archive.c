#define _POSIX_C_SOURCE 200809L

#include "archive.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "miniz.h"
#include "storage.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_LINUX)
#include "psram.h"

static void* take(size_t size, bool* over_limit) {
	void* memory = psram_take(PSRAM_ARCHIVE, size);
	*over_limit =
		memory == NULL && psram_room(PSRAM_ARCHIVE) < size + PSRAM_HEADER;
	return memory;
}

static void give(void* memory) { psram_give(PSRAM_ARCHIVE, memory); }
#else
static void* take(size_t size, bool* over_limit) {
	*over_limit = false;
	return malloc(size);
}

static void give(void* memory) { free(memory); }
#endif

enum {
	PATH_LENGTH = 1024,
	COPY_SIZE = ARCHIVE_COPY_BYTES,
	HEADER = ARCHIVE_BLOCK_HEADER,
	LEVEL = MZ_BEST_SPEED,
	UNIX_HOST = 3,
	TYPE_MASK = 0170000,
	LINK_TYPE = 0120000,
};

#define FAIL(j, ...)                                                 \
	(((j)->error_size > 0                                            \
		  ? (void)snprintf((j)->error, (j)->error_size, __VA_ARGS__) \
		  : (void)0),                                                \
	 -1)

typedef struct {
	mz_zip_archive zip;
	char* error;
	size_t error_size;
	dev_t output_device;
	ino_t output_inode;
	size_t name_start;
	size_t root_length;
	uint8_t* copy;
	size_t held;
	bool over_limit;
	char path[PATH_LENGTH];
} job;

static void* work_take(void* opaque, size_t items, size_t size) {
	job* j = opaque;
	if (size != 0 && items > (SIZE_MAX - HEADER) / size) {
		j->over_limit = true;
		return NULL;
	}
	const size_t bytes = items * size + HEADER;
	if (bytes > ARCHIVE_WORK_BYTES - j->held) {
		j->over_limit = true;
		return NULL;
	}
	size_t* block = take(bytes, &j->over_limit);
	if (block == NULL) {
		return NULL;
	}
	block[0] = bytes;
	j->held += bytes;
	return (unsigned char*)block + HEADER;
}

static void work_give(void* opaque, void* memory) {
	if (memory != NULL) {
		job* j = opaque;
		size_t* block = (size_t*)((unsigned char*)memory - HEADER);
		j->held -= block[0];
		give(block);
	}
}

static void* work_resize(void* opaque, void* memory, size_t items,
						 size_t size) {
	void* grown = work_take(opaque, items, size);
	if (grown != NULL && memory != NULL) {
		const size_t kept =
			((size_t*)((unsigned char*)memory - HEADER))[0] - HEADER;
		const size_t wanted = items * size;
		memcpy(grown, memory, kept < wanted ? kept : wanted);
		work_give(opaque, memory);
	}
	return grown;
}

static const char* memory_error(bool over_limit) {
	return over_limit ? "it needs more memory than the Device sets aside for "
						"archive work"
					  : "not enough memory for the archive";
}

static const char* reason(job* j) {
	const mz_zip_error code = mz_zip_peek_last_error(&j->zip);
	return code == MZ_ZIP_ALLOC_FAILED ? memory_error(j->over_limit)
									   : mz_zip_get_error_string(code);
}

static job* start(char* error, size_t error_size, bool extracting) {
	if (error != NULL && error_size > 0) {
		error[0] = '\0';
	}
	job* j = calloc(1, sizeof *j);
	if (j != NULL && extracting) {
		j->copy = take(COPY_SIZE, &j->over_limit);
	}
	if (j == NULL || (extracting && j->copy == NULL)) {
		if (error != NULL && error_size > 0) {
			(void)snprintf(error, error_size, "Cannot start archive work: %s.",
						   memory_error(j != NULL && j->over_limit));
		}
		free(j);
		return NULL;
	}
	j->zip.m_pAlloc = work_take;
	j->zip.m_pFree = work_give;
	j->zip.m_pRealloc = work_resize;
	j->zip.m_pAlloc_opaque = j;
	j->error = error;
	j->error_size = error != NULL ? error_size : 0;
	return j;
}

static void finish(job* j) {
	give(j->copy);
	free(j);
}

typedef struct {
	DIR* directory;
	size_t path_length;
} DirectoryFrame;

enum { MAX_DEPTH = PATH_LENGTH / 2 };
_Static_assert(MAX_DEPTH * sizeof(DirectoryFrame) <= COPY_SIZE,
			   "ZIP traversal must fit the extraction buffer budget");

typedef struct {
	DirectoryFrame* frames;
	size_t depth;
} Walk;

static int enter_folder(job* j, Walk* walk, const struct stat* status) {
	const size_t length = strlen(j->path);
	if (length + 1 >= sizeof j->path || walk->depth == MAX_DEPTH) {
		return FAIL(j, "The path of %s is too long.", j->path + j->name_start);
	}
	if (walk->frames == NULL) {
		walk->frames = take(MAX_DEPTH * sizeof(*walk->frames), &j->over_limit);
		if (walk->frames == NULL) {
			return FAIL(j, "Cannot start traversal: %s.",
						memory_error(j->over_limit));
		}
	}
	j->path[length] = '/';
	j->path[length + 1] = '\0';
	time_t modified = status->st_mtime;
	const mz_bool added = mz_zip_writer_add_mem_ex_v2(
		&j->zip, j->path + j->name_start, NULL, 0, NULL, 0, LEVEL, 0, 0,
		&modified, NULL, 0, NULL, 0);
	j->path[length] = '\0';
	if (!added) {
		return FAIL(j, "Cannot add %s to the archive: %s.",
					j->path + j->name_start, reason(j));
	}
	DIR* folder = opendir(j->path);
	if (folder == NULL) {
		return FAIL(j, "Cannot read the folder %s: %s.",
					j->path + j->name_start, strerror(errno));
	}
	walk->frames[walk->depth++] = (DirectoryFrame){folder, length};
	return 0;
}

static int add_file(job* j, const struct stat* status) {
	FILE* input = fopen(j->path, "rb");
	if (input == NULL) {
		return FAIL(j, "Cannot read %s: %s.", j->path + j->name_start,
					strerror(errno));
	}
	const mz_bool added = mz_zip_writer_add_cfile(
		&j->zip, j->path + j->name_start, input, (mz_uint64)status->st_size,
		&status->st_mtime, NULL, 0, LEVEL, NULL, 0, NULL, 0);
	(void)fclose(input);
	return added ? 0
				 : FAIL(j, "Cannot add %s to the archive: %s.",
						j->path + j->name_start, reason(j));
}

static int add_entry(job* j, Walk* walk) {
	struct stat status;
	if (stat(j->path, &status) != 0) {
		return FAIL(j, "Cannot read %s: %s.", j->path + j->name_start,
					strerror(errno));
	}
	if (status.st_dev == j->output_device && status.st_ino == j->output_inode) {
		return 0;
	}
	if (S_ISDIR(status.st_mode)) {
		return enter_folder(j, walk, &status);
	}
	if (S_ISREG(status.st_mode)) {
		return add_file(j, &status);
	}
	return FAIL(j, "%s is neither a file nor a folder.",
				j->path + j->name_start);
}

static int add_tree(job* j) {
	Walk walk = {0};
	int result = add_entry(j, &walk);
	while (result == 0 && walk.depth != 0) {
		const DirectoryFrame parent = walk.frames[walk.depth - 1];
		const size_t length = parent.path_length;
		j->path[length] = '\0';
		errno = 0;
		const struct dirent* item = readdir(parent.directory);
		if (item == NULL) {
			if (errno != 0) {
				result = FAIL(j, "Cannot read the folder %s: %s.",
							  j->path + j->name_start, strerror(errno));
			}
			(void)closedir(parent.directory);
			walk.depth--;
			continue;
		}
		if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0) {
			continue;
		}
		const int written = snprintf(j->path + length, sizeof j->path - length,
									 "/%s", item->d_name);
		if (written < 0 || (size_t)written >= sizeof j->path - length) {
			j->path[length] = '\0';
			result = FAIL(j, "The path of %s/%s is too long.",
						  j->path + j->name_start, item->d_name);
		} else if (storage_root() == NULL || storage_public_path(j->path)) {
			result = add_entry(j, &walk);
		}
	}
	while (walk.depth != 0) {
		(void)closedir(walk.frames[--walk.depth].directory);
	}
	give(walk.frames);
	return result;
}

static int zip(job* j, const char* source, const char* zip_path) {
	size_t length = strlen(source);
	while (length > 1 && source[length - 1] == '/') {
		length--;
	}
	if (length >= sizeof j->path) {
		return FAIL(j, "The path of %s is too long.", source);
	}
	memcpy(j->path, source, length);
	j->path[length] = '\0';
	const char* slash = strrchr(j->path, '/');
	j->name_start = slash != NULL ? (size_t)(slash - j->path) + 1 : 0;
	if (j->path[j->name_start] == '\0') {
		return FAIL(j, "%s has no name to put into the archive.", source);
	}
	if (!mz_zip_writer_init_file(&j->zip, zip_path, 0)) {
		return FAIL(j, "Cannot create the archive %s: %s.", zip_path,
					reason(j));
	}
	struct stat status;
	int result = stat(zip_path, &status);
	if (result != 0) {
		result = FAIL(j, "Cannot create the archive %s: %s.", zip_path,
					  strerror(errno));
	} else {
		j->output_device = status.st_dev;
		j->output_inode = status.st_ino;
		result = add_tree(j);
	}
	if (result == 0 && !mz_zip_writer_finalize_archive(&j->zip)) {
		result =
			FAIL(j, "Cannot write the archive %s: %s.", zip_path, reason(j));
	}
	if (!mz_zip_writer_end(&j->zip) && result == 0) {
		result =
			FAIL(j, "Cannot write the archive %s: %s.", zip_path, reason(j));
	}
	if (result != 0) {
		(void)unlink(zip_path);
	}
	return result;
}

int archive_zip(const char* folder_or_file, const char* zip_path, char* error,
				size_t error_size) {
	job* j = start(error, error_size, false);
	if (j == NULL) {
		return -1;
	}
	const int result = zip(j, folder_or_file, zip_path);
	finish(j);
	return result;
}

static bool safe_name(char* name) {
	for (char* c = name; *c != '\0'; c++) {
		if (*c == '\\') {
			*c = '/';
		}
	}
	if (name[0] == '\0' || name[0] == '/' || strchr(name, ':') != NULL) {
		return false;
	}
	const char* part = name;
	while (*part != '\0') {
		const char* end = strchr(part, '/');
		const size_t length = end != NULL ? (size_t)(end - part) : strlen(part);
		if (length == 0 || (length == 1 && part[0] == '.') ||
			(length == 2 && part[0] == '.' && part[1] == '.')) {
			return false;
		}
		part = end != NULL ? end + 1 : part + length;
	}
	return true;
}

static int target_of(job* j, mz_uint index, mz_zip_archive_file_stat* entry,
					 bool* directory) {
	if (!mz_zip_reader_file_stat(&j->zip, index, entry)) {
		return FAIL(j, "The archive is damaged: %s.", reason(j));
	}
	if (entry->m_is_encrypted) {
		return FAIL(j, "%s is encrypted. Encrypted archives are not supported.",
					entry->m_filename);
	}
	if (!entry->m_is_supported) {
		return FAIL(j,
					"%s uses a compression method other than stored or "
					"deflate, which is not supported.",
					entry->m_filename);
	}
	if ((entry->m_version_made_by >> 8) == UNIX_HOST &&
		((entry->m_external_attr >> 16) & TYPE_MASK) == LINK_TYPE) {
		return FAIL(j, "%s is a symbolic link, which the storage cannot hold.",
					entry->m_filename);
	}
	*directory = mz_zip_reader_is_file_a_directory(&j->zip, index);
	const size_t length = strlen(entry->m_filename);
	if (length > 0 && entry->m_filename[length - 1] == '/') {
		entry->m_filename[length - 1] = '\0';
		*directory = true;
	}
	if (!safe_name(entry->m_filename)) {
		return FAIL(
			j,
			"%s points outside the target folder, so the archive is refused.",
			entry->m_filename);
	}
	const int written =
		snprintf(j->path + j->root_length, sizeof j->path - j->root_length,
				 "/%s", entry->m_filename);
	if (written < 0 || (size_t)written >= sizeof j->path - j->root_length) {
		return FAIL(j, "The path of %s is too long.", entry->m_filename);
	}
	if (storage_root() != NULL && !storage_public_path(j->path)) {
		return FAIL(j, "The path of %s is not public.", entry->m_filename);
	}
	return 0;
}

static int make_folder(job* j) {
	if (mkdir(j->path, 0755) == 0) {
		return 0;
	}
	const int cause = errno;
	struct stat status;
	if (stat(j->path, &status) == 0 && S_ISDIR(status.st_mode)) {
		return 0;
	}
	return FAIL(j, "Cannot create the folder %s: %s.",
				j->path + j->root_length + 1, strerror(cause));
}

static int make_parents(job* j) {
	for (char* c = j->path + j->root_length + 1; *c != '\0'; c++) {
		if (*c != '/') {
			continue;
		}
		*c = '\0';
		const int result = make_folder(j);
		*c = '/';
		if (result != 0) {
			return result;
		}
	}
	return 0;
}

static int write_all(job* j, int output, const uint8_t* data, size_t length) {
	while (length > 0) {
		const ssize_t written = write(output, data, length);
		if (written < 0 && errno == EINTR) {
			continue;
		}
		if (written <= 0) {
			return FAIL(j, "Cannot write %s: %s.", j->path + j->root_length + 1,
						written < 0 ? strerror(errno) : "no space");
		}
		data += written;
		length -= (size_t)written;
	}
	return 0;
}

static int extract_file(job* j, mz_uint index) {
	if (make_parents(j) != 0) {
		return -1;
	}
	const int output = open(j->path, O_WRONLY | O_CREAT | O_EXCL, 0644);
	if (output < 0) {
		return FAIL(j, "Cannot create %s: %s.", j->path + j->root_length + 1,
					strerror(errno));
	}
	mz_zip_reader_extract_iter_state* state =
		mz_zip_reader_extract_iter_new(&j->zip, index, 0);
	int result = state == NULL ? FAIL(j, "Cannot extract %s: %s.",
									  j->path + j->root_length + 1, reason(j))
							   : 0;
	while (result == 0) {
		const size_t got =
			mz_zip_reader_extract_iter_read(state, j->copy, COPY_SIZE);
		if (got == 0) {
			break;
		}
		result = write_all(j, output, j->copy, got);
	}
	if (state != NULL && !mz_zip_reader_extract_iter_free(state) &&
		result == 0) {
		result = FAIL(j, "Cannot extract %s: %s.", j->path + j->root_length + 1,
					  reason(j));
	}
	if (close(output) != 0 && result == 0) {
		result = FAIL(j, "Cannot write %s: %s.", j->path + j->root_length + 1,
					  strerror(errno));
	}
	if (result != 0) {
		(void)unlink(j->path);
	}
	return result;
}

static int check_entries(job* j, mz_uint count) {
	for (mz_uint i = 0; i < count; i++) {
		mz_zip_archive_file_stat entry;
		bool directory = false;
		if (target_of(j, i, &entry, &directory) != 0) {
			return -1;
		}
		struct stat status;
		if (stat(j->path, &status) == 0 &&
			!(directory && S_ISDIR(status.st_mode))) {
			return FAIL(j, "%s exists already in the target folder.",
						entry.m_filename);
		}
	}
	return 0;
}

static int extract_entries(job* j, mz_uint count) {
	for (mz_uint i = 0; i < count; i++) {
		mz_zip_archive_file_stat entry;
		bool directory = false;
		if (target_of(j, i, &entry, &directory) != 0) {
			return -1;
		}
		const int result = directory
							   ? (make_parents(j) != 0 ? -1 : make_folder(j))
							   : extract_file(j, i);
		if (result != 0) {
			return result;
		}
	}
	return 0;
}

static int unzip(job* j, const char* zip_path, const char* target) {
	size_t length = strlen(target);
	while (length > 1 && target[length - 1] == '/') {
		length--;
	}
	if (length >= sizeof j->path) {
		return FAIL(j, "The path of %s is too long.", target);
	}
	memcpy(j->path, target, length);
	j->path[length] = '\0';
	j->root_length = (length == 1 && target[0] == '/') ? 0 : length;
	struct stat status;
	if (stat(j->path, &status) != 0 || !S_ISDIR(status.st_mode)) {
		return FAIL(j, "The target folder %s does not exist.", target);
	}
	if (!mz_zip_reader_init_file(&j->zip, zip_path, 0)) {
		return mz_zip_peek_last_error(&j->zip) == MZ_ZIP_ALLOC_FAILED
				   ? FAIL(j, "The archive %s: %s.", zip_path, reason(j))
				   : FAIL(j, "%s is not a zip archive or is damaged: %s.",
						  zip_path, reason(j));
	}
	const mz_uint count = mz_zip_reader_get_num_files(&j->zip);
	int result = check_entries(j, count);
	if (result == 0) {
		result = extract_entries(j, count);
	}
	(void)mz_zip_reader_end(&j->zip);
	return result;
}

int archive_unzip(const char* zip_path, const char* target_folder, char* error,
				  size_t error_size) {
	job* j = start(error, error_size, true);
	if (j == NULL) {
		return -1;
	}
	const int result = unzip(j, zip_path, target_folder);
	finish(j);
	return result;
}
