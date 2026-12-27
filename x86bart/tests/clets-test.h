#ifndef BART_CLETS_TEST_H
#define BART_CLETS_TEST_H

#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
	char signature[2];
	uint8_t zero[58];
	uint32_t ne_header_at;
} NeStub;

typedef struct {
	char signature[2];
	uint8_t linker[2];
	uint16_t entry_table_at, entry_table_size;
	uint8_t checksum_to_stack[12];
	uint16_t ip, cs;
	uint8_t stack_pointer[4];
	uint16_t segments;
	uint8_t modules_and_names[4];
	uint16_t segment_table_at;
	uint8_t other_tables[14];
	uint16_t sector_shift;
	uint8_t rest[12];
} NeHeader;

typedef struct {
	uint16_t sector, size, flags, memory;
} NeSegment;

typedef struct {
	NeStub stub;
	NeHeader header;
	NeSegment segment;
	uint8_t entry_table[24];
} NeStart;

typedef struct {
	uint16_t count;
	uint8_t kind, target_kind;
	uint16_t offset, target_segment, target_offset;
} NeRelocations;

_Static_assert(sizeof(NeStub) == 64 && sizeof(NeHeader) == 64 &&
				   sizeof(NeStart) == 160 && sizeof(NeRelocations) == 10,
			   "NE layout");

enum { NE_HAS_RELOCATIONS = 0x100, NE_IS_DATA = 1, NE_SELECTOR = 2 };

static char work[1024];

static inline void leave_work(void) {
	DIR* folder = opendir(".");
	for (struct dirent* file; folder && (file = readdir(folder));) {
		if (file->d_name[0] != '.') {
			unlink(file->d_name);
		}
	}
	if (folder) {
		closedir(folder);
	}
	rmdir(work);
}

__attribute__((noreturn, format(printf, 1, 2))) static inline void fail(
	const char* format, ...) {
	va_list args;
	va_start(args, format);
	vprintf(format, args);
	va_end(args);
	putchar('\n');
	exit(1);
}

static inline void enter_work(void) {
	const char* base = getenv("TMPDIR");
	snprintf(work, sizeof work, "%s/clets.XXXXXX", base ? base : "/tmp");
	if (!mkdtemp(work) || chdir(work)) {
		fail("%s: cannot make the work folder", work);
	}
	atexit(leave_work);
}

static inline FILE* open_file(const char* name, const char* mode) {
	FILE* f = fopen(name, mode);
	if (!f) {
		fail("%s: cannot open", name);
	}
	return f;
}

static inline void add_bytes(const char* name, const void* data, size_t size) {
	FILE* f = open_file(name, "ab");
	if (fwrite(data, 1, size, f) != size || fclose(f)) {
		fail("%s: cannot write", name);
	}
}

static inline size_t read_bytes(const char* name, uint8_t* data, size_t room) {
	FILE* f = open_file(name, "rb");
	size_t size = fread(data, 1, room, f);
	fclose(f);
	return size;
}

static inline void expect_text(const char* name, const char* expected) {
	char text[4096];
	text[read_bytes(name, (uint8_t*)text, sizeof text - 1)] = 0;
	if (strcmp(text, expected)) {
		fail("%s holds:\n%s\nexpected:\n%s", name, text, expected);
	}
}

static inline void run(int expected, char* const command[]) {
	fflush(stdout);
	pid_t child = fork();
	if (!child) {
		int out = open("stdout", O_WRONLY | O_CREAT | O_TRUNC, 0600);
		int err = open("stderr", O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (out >= 0 && err >= 0 && dup2(out, 1) >= 0 && dup2(err, 2) >= 0) {
			execv(command[0], command);
		}
		_exit(127);
	}
	int status;
	if (child < 0 || waitpid(child, &status, 0) != child) {
		fail("%s: cannot run", command[0]);
	}
	status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
	if (status == expected) {
		return;
	}
	char out[4096], err[4096];
	out[read_bytes("stdout", (uint8_t*)out, sizeof out - 1)] = 0;
	err[read_bytes("stderr", (uint8_t*)err, sizeof err - 1)] = 0;
	fail("%s: exit status %d, expected %d\n%s%s", command[0], status, expected,
		 out, err);
}

#endif
