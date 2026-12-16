#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <unistd.h>

static const char* exact;
static const char* above;
static const char* armed;

__attribute__((constructor)) static void read_settings(void) {
	exact = getenv("PICTURE_REFUSE_BYTES");
	above = getenv("PICTURE_REFUSE_ABOVE");
	armed = getenv("PICTURE_REFUSE_WHEN");
}

static bool refused(size_t size) {
	if (exact != NULL && size == strtoul(exact, NULL, 10)) {
		return true;
	}
	return above != NULL && armed != NULL &&
		   size > strtoul(above, NULL, 10) && access(armed, F_OK) == 0;
}

static void* refusing_malloc(size_t size) {
	if (refused(size)) {
		errno = ENOMEM;
		return NULL;
	}
	return malloc(size);
}

static void* refusing_calloc(size_t count, size_t size) {
	if (size != 0 && count <= (size_t)-1 / size && refused(count * size)) {
		errno = ENOMEM;
		return NULL;
	}
	return calloc(count, size);
}

static void* refusing_realloc(void* memory, size_t size) {
	if (refused(size)) {
		errno = ENOMEM;
		return NULL;
	}
	return realloc(memory, size);
}

#define INTERPOSE(type, replacement, original)                  \
	static const struct {                                       \
		type replacing;                                         \
		type replaced;                                          \
	} interpose_##original                                      \
		__attribute__((used, section("__DATA,__interpose"))) = { \
			replacement, original}

typedef void* Allocate(size_t);
typedef void* Clear(size_t, size_t);
typedef void* Grow(void*, size_t);
INTERPOSE(Allocate*, refusing_malloc, malloc);
INTERPOSE(Clear*, refusing_calloc, calloc);
INTERPOSE(Grow*, refusing_realloc, realloc);
