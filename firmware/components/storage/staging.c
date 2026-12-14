#define _POSIX_C_SOURCE 200809L
#include "staging.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "storage-io.h"

enum { COPY_BUFFER = 4096 };

bool storage_stat_source(const char* path, struct stat* info) {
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

char* storage_child_path(const char* folder, const char* name) {
	size_t length = strlen(folder) + strlen(name) + 2;
	char* path = malloc(length);
	if (path) {
		(void)snprintf(path, length, "%s/%s", folder, name);
	}
	return path;
}

const char* storage_next_entry_name(DIR* dir) {
	for (;;) {
		errno = 0;
		struct dirent* item = readdir(dir);
		if (!item) {
			return NULL;
		}
		if (strcmp(item->d_name, ".") && strcmp(item->d_name, "..")) {
			return item->d_name;
		}
	}
}

StageCopyResult storage_stage_file(const char* source, const char* stage) {
	struct stat info;
	if (!storage_stat_source(source, &info) || !S_ISREG(info.st_mode)) {
		return STAGE_INVALID_SOURCE;
	}
	int in = open(source, O_RDONLY);
	if (in < 0) {
		return STAGE_OPEN_FAILED;
	}
	int out = open(stage, O_RDWR | O_CREAT | O_EXCL, 0644);
	void* data = malloc(COPY_BUFFER);
	bool ok = out >= 0 && data;
	off_t remaining = info.st_size;
	while (ok && remaining > 0) {
		size_t length =
			remaining > COPY_BUFFER ? COPY_BUFFER : (size_t)remaining;
		ok = read(in, data, length) == (ssize_t)length &&
			 write(out, data, length) == (ssize_t)length;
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
	return ok ? STAGE_COPIED : STAGE_COPY_FAILED;
}

bool storage_remove_stage(const char* path) {
	struct stat info;
	if (!storage_stat_source(path, &info)) {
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
		const char* name = storage_next_entry_name(dir);
		if (!name) {
			ok = errno == 0;
			break;
		}
		char* file = storage_child_path(path, name);
		bool removed = file && storage_stat_source(file, &info) &&
					   S_ISREG(info.st_mode) && unlink(file) == 0;
		free(file);
		if (!removed) {
			break;
		}
	}
	return closedir(dir) == 0 && ok && rmdir(path) == 0;
}
