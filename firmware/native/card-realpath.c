#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static char* text_realpath(const char* path, char* resolved) {
	char* out = resolved != NULL ? resolved : malloc(PATH_MAX);
	if (out == NULL) {
		return NULL;
	}
	size_t used = 0;
	while (*path != '\0') {
		const size_t length = strcspn(path, "/");
		if (length == 2 && strncmp(path, "..", 2) == 0) {
			while (used > 0 && out[--used] != '/') {
			}
		} else if (length > 0 && (length != 1 || *path != '.')) {
			if (used + length + 2 > PATH_MAX) {
				if (resolved == NULL) {
					free(out);
				}
				errno = E2BIG;
				return NULL;
			}
			out[used++] = '/';
			memcpy(out + used, path, length);
			used += length;
		}
		path += length;
		path += *path == '/';
	}
	if (used == 0) {
		out[used++] = '/';
	}
	out[used] = '\0';
	return out;
}

typedef char* Resolve(const char*, char*);
static const struct {
	Resolve* replacing;
	Resolve* replaced;
} interpose_realpath __attribute__((used, section("__DATA,__interpose"))) = {
	text_realpath, realpath};
