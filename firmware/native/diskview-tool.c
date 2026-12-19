#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fat-volume.h"

typedef struct {
	char path[1024];
	diskview_entry entry;
} item;

typedef struct {
	item* items;
	size_t count;
	size_t capacity;
	const char* folder;
} collected;

static unsigned image_reads;

static int read_at(void* context, uint64_t offset, void* buffer,
				   size_t length) {
	const int* fd = context;
	image_reads++;
	return pread(*fd, buffer, length, (off_t)offset) == (ssize_t)length ? 0
																		: -1;
}

static int write_at(void* context, uint64_t offset, const void* buffer,
					size_t length) {
	const int* fd = context;
	return pwrite(*fd, buffer, length, (off_t)offset) == (ssize_t)length ? 0
																		 : -1;
}

static int to_stdout(void* context, const void* data, size_t length) {
	(void)context;
	return fwrite(data, 1, length, stdout) == length ? 0 : -1;
}

typedef struct {
	FILE* file;
	size_t stop;
} input;

static int from_file(void* context, void* buffer, size_t capacity,
					 size_t* got) {
	input* source = context;
	*got = fread(buffer, 1, capacity < source->stop ? capacity : source->stop,
				 source->file);
	source->stop -= *got;
	return source->stop == 0 || ferror(source->file) ? -1 : 0;
}

static int collect(void* context, const diskview_entry* entry) {
	collected* c = context;
	if (c->count == c->capacity) {
		const size_t capacity = c->capacity ? c->capacity * 2 : 64;
		item* grown = realloc(c->items, capacity * sizeof *grown);
		if (grown == NULL) {
			return -1;
		}
		c->items = grown;
		c->capacity = capacity;
	}
	item* i = &c->items[c->count++];
	(void)snprintf(i->path, sizeof i->path, "%s%s%s", c->folder,
				   c->folder[0] ? "/" : "", entry->name);
	i->entry = *entry;
	return 0;
}

static void print(const item* i) {
	const diskview_entry* e = &i->entry;
	printf("%s%s\t%u\t%c%c%c%c\t%04u-%02u-%02u %02u:%02u:%02u\n", i->path,
		   (e->attributes & DISKVIEW_FOLDER) ? "/" : "", (unsigned)e->size,
		   (e->attributes & DISKVIEW_READ_ONLY) ? 'R' : '-',
		   (e->attributes & DISKVIEW_HIDDEN) ? 'H' : '-',
		   (e->attributes & DISKVIEW_SYSTEM) ? 'S' : '-',
		   (e->attributes & DISKVIEW_ARCHIVE) ? 'A' : '-', e->year, e->month,
		   e->day, e->hour, e->minute, e->second);
}

static int list(diskview* view, const char* folder, int recursive, char* error,
				size_t error_size) {
	collected c = {NULL, 0, 0, folder};
	int result = diskview_list(view, folder, collect, &c, error, error_size);
	for (size_t i = 0; result == 0 && i < c.count; i++) {
		print(&c.items[i]);
		if (recursive && (c.items[i].entry.attributes & DISKVIEW_FOLDER)) {
			result = list(view, c.items[i].path, recursive, error, error_size);
		}
	}
	free(c.items);
	return result;
}

static int usage(void) {
	(void)fputs(
		"Usage: diskview-tool [--read-only] IMAGE list FOLDER | tree | read FILE [OFFSET] | blocks FILE BYTES | "
		"write FILE SOURCE | replace FILE SOURCE [STOP] | mkdir FOLDER | delete PATH | rename PATH NAME\n",
		stderr);
	return 2;
}

static int blocks(diskview* view, const char* path, size_t length, char* error,
				  size_t error_size) {
	diskview_file file;
	int result = diskview_find(view, path, &file, error, error_size);
	char* block = malloc(length);
	image_reads = 0;
	for (uint64_t offset = 0; result == 0 && offset < file.size;) {
		const size_t wanted =
			file.size - offset < length ? (size_t)(file.size - offset) : length;
		result = diskview_file_read(view, &file, offset, block, wanted, error,
									error_size);
		if (result == 0) {
			result = to_stdout(NULL, block, wanted);
		}
		offset += wanted;
	}
	free(block);
	(void)fprintf(stderr, "%u image reads\n", image_reads);
	return result;
}

static time_t modified(time_t fallback) {
	const char* epoch = getenv("SOURCE_DATE_EPOCH");
	return epoch == NULL ? fallback : (time_t)strtoll(epoch, NULL, 10);
}

int main(int argc, char** argv) {
	const int read_only = argc > 1 && strcmp(argv[1], "--read-only") == 0;
	argc -= read_only;
	argv += read_only;
	if (argc < 3) {
		return usage();
	}
	const char* command = argv[2];
	const int replace = strcmp(command, "replace") == 0;
	const int writes = !read_only && (replace || strcmp(command, "write") == 0 ||
									  strcmp(command, "mkdir") == 0 ||
									  strcmp(command, "delete") == 0 ||
									  strcmp(command, "rename") == 0);
	int fd = open(argv[1], writes ? O_RDWR : O_RDONLY);
	struct stat status;
	if (fd < 0 || fstat(fd, &status) != 0) {
		perror(argv[1]);
		return 1;
	}
	char error[512] = "";
	char stored[DISKVIEW_NAME] = "";
	diskview* view =
		diskview_open(read_at, writes ? write_at : NULL, &fd,
					  (uint64_t)status.st_size, error, sizeof error);
	if (view == NULL) {
		(void)fprintf(stderr, "%s\n", error);
		return 1;
	}
	int result;
	if (strcmp(command, "list") == 0 && argc == 4) {
		result = list(view, argv[3], 0, error, sizeof error);
	} else if (strcmp(command, "tree") == 0 && argc == 3) {
		result = list(view, "", 1, error, sizeof error);
	} else if (strcmp(command, "read") == 0 && (argc == 4 || argc == 5)) {
		result = diskview_read(view, argv[3],
							   argc == 5 ? strtoull(argv[4], NULL, 10) : 0,
							   to_stdout, NULL, error, sizeof error);
	} else if (strcmp(command, "blocks") == 0 && argc == 5) {
		result = blocks(view, argv[3], strtoul(argv[4], NULL, 10), error,
						sizeof error);
	} else if ((strcmp(command, "write") == 0 && argc == 5) ||
			   (replace && (argc == 5 || argc == 6))) {
		FILE* source = fopen(argv[4], "rb");
		input limited = {source, argc == 6 ? strtoull(argv[5], NULL, 10) : SIZE_MAX};
		struct stat source_status;
		if (source == NULL || fstat(fileno(source), &source_status) != 0) {
			perror(argv[4]);
			result = 1;
		} else {
			result = diskview_write(view, argv[3], modified(source_status.st_mtime),
									replace, from_file, &limited, stored, error,
									sizeof error);
		}
		if (source != NULL) {
			(void)fclose(source);
		}
	} else if (strcmp(command, "mkdir") == 0 && argc == 4) {
		result = diskview_make_folder(view, argv[3], modified(time(NULL)), stored,
									  error, sizeof error);
	} else if (strcmp(command, "delete") == 0 && argc == 4) {
		result = diskview_delete(view, argv[3], error, sizeof error);
	} else if (strcmp(command, "rename") == 0 && argc == 5) {
		result = diskview_rename(view, argv[3], argv[4], stored, error,
								 sizeof error);
	} else {
		result = usage();
	}
	diskview_close(view);
	(void)close(fd);
	if (result == 2) {
		return 2;
	}
	if (result != 0) {
		(void)fprintf(stderr, "%s\n", error);
		return 1;
	}
	if (stored[0] != '\0') {
		printf("%s\n", stored);
	}
	return fflush(stdout) == 0 ? 0 : 1;
}
