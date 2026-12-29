#ifndef BART_CLETS_TEST_H
#define BART_CLETS_TEST_H

#include <dirent.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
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

typedef struct {
	uint32_t size, base, flags, first_page, pages, reserved;
} LeObject;

typedef struct {
	char signature[8];
	uint16_t cpu, system;
	uint32_t version, module_flags, pages, start_and_stack[4], page_size,
		last_page_size;
	uint32_t section_sizes[4], object_table_at, objects, page_map_at,
		other_tables[7];
	uint32_t fixup_pages_at, fixup_records_at, imports[4], pages_at;
} LeHeader;

typedef struct {
	LeHeader header;
	LeObject object;
	uint8_t page_map[4];
	uint32_t fixup_page[2];
	uint8_t record[7], end;
} LeStart;

typedef struct {
	char signature[4];
	uint16_t version, flags;
	uint32_t start_object, start, stack_object, stack, object_table_at, objects,
		fixups_at, data_at;
} Pmw1Header;

typedef struct {
	uint32_t size, stored, flags, fixups_at, fixup_blocks, unpacked;
} Pmw1Object;

typedef struct {
	uint16_t stored, unpacked;
	uint8_t data[15];
} Pmw1Fixups;

typedef struct {
	Pmw1Header header;
	Pmw1Object object;
	Pmw1Fixups fixups;
	uint8_t code[10];
} Pmw1Start;

_Static_assert(sizeof(Pmw1Header) == 40 && sizeof(Pmw1Object) == 24 &&
				   offsetof(Pmw1Start, code) == 84,
			   "PMW1 layout");

_Static_assert(sizeof(LeHeader) == 0x84 && sizeof(LeStart) == 0xb0,
			   "LE layout");

_Static_assert(sizeof(NeStub) == 64 && sizeof(NeHeader) == 64 &&
				   sizeof(NeStart) == 160 && sizeof(NeRelocations) == 10,
			   "NE layout");

enum { NE_HAS_RELOCATIONS = 0x100, NE_IS_DATA = 1, NE_SELECTOR = 2 };
enum { LE_READABLE = 1, LE_WRITABLE = 2, LE_EXECUTABLE = 4, LE_32BIT = 0x2000 };
enum { LE_OFFSET16 = 5, LE_OFFSET32 = 7 };

static char work[1024];

static inline void delete_work(void) {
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
	atexit(delete_work);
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

static inline bool is_compared_line(const char* line) {
	static const char* const start[] = {"segments", "block ", "  interp",
										"  native"};
	for (size_t i = 0; i < sizeof start / sizeof *start; i++) {
		if (!strncmp(line, start[i], strlen(start[i]))) {
			return true;
		}
	}
	return false;
}

static inline void expect_blocks(const char* name, FILE* expected) {
	FILE* ir = open_file(name, "r");
	char have[4096], want[4096];
	for (int number = 1;; number++) {
		bool more = fgets(want, sizeof want, expected);
		if (!more) {
			strcpy(want, "no more lines\n");
		}
		do {
			if (!fgets(have, sizeof have, ir)) {
				if (!more) {
					return;
				}
				strcpy(have, "no more lines\n");
				break;
			}
		} while (!is_compared_line(have));
		if (strcmp(have, want)) {
			fail("qgen wrote: %sline %d expects: %s", have, number, want);
		}
	}
}

#endif
