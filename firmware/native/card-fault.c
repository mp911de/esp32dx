#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <unistd.h>

static const char* order;
static const char* target;
static _Atomic(FILE*) broken;
static unsigned left;
static char kind[8];

__attribute__((constructor)) static void read_settings(void) {
	order = getenv("CARD_FAULT_ORDER");
	target = getenv("CARD_FAULT_FILE");
}

static void take_order(void) {
	FILE* file = order != NULL ? fopen(order, "r") : NULL;
	if (file == NULL) {
		return;
	}
	if (fscanf(file, "%7s %u", kind, &left) != 2) {
		left = 0;
	}
	(void)fclose(file);
	(void)unlink(order);
}

static bool fails(FILE* file, const char* operation) {
	char path[MAXPATHLEN];
	const int descriptor = fileno(file);
	if (target == NULL || descriptor < 0 ||
		fcntl(descriptor, F_GETPATH, path) != 0 ||
		strstr(path, target) == NULL) {
		return false;
	}
	take_order();
	if (atomic_load(&broken) == file) {
		return true;
	}
	if (left == 0 || strcmp(kind, operation) != 0) {
		return false;
	}
	left--;
	atomic_store(&broken, file);
	errno = EIO;
	return true;
}

static size_t faulty_fread(void* data, size_t size, size_t count, FILE* file) {
	return fails(file, "read") ? 0 : fread(data, size, count, file);
}

static size_t faulty_fwrite(const void* data, size_t size, size_t count,
							FILE* file) {
	return fails(file, "write") ? 0 : fwrite(data, size, count, file);
}

static int faulty_ferror(FILE* file) {
	return atomic_load(&broken) == file || ferror(file);
}

static void faulty_clearerr(FILE* file) {
	FILE* expected = file;
	(void)atomic_compare_exchange_strong(&broken, &expected, NULL);
	clearerr(file);
}

#define INTERPOSE(type, replacement, original)                  \
	static const struct {                                       \
		type replacing;                                         \
		type replaced;                                          \
	} interpose_##original                                      \
		__attribute__((used, section("__DATA,__interpose"))) = { \
			replacement, original}

typedef size_t Read(void*, size_t, size_t, FILE*);
typedef size_t Write(const void*, size_t, size_t, FILE*);
typedef int Failed(FILE*);
typedef void Clear(FILE*);
INTERPOSE(Read*, faulty_fread, fread);
INTERPOSE(Write*, faulty_fwrite, fwrite);
INTERPOSE(Failed*, faulty_ferror, ferror);
INTERPOSE(Clear*, faulty_clearerr, clearerr);
