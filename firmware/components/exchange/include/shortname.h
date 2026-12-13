#ifndef ESP386DX_SHORTNAME_H
#define ESP386DX_SHORTNAME_H

#include <stdbool.h>
#include <stddef.h>

enum { SHORTNAME_BASE = 8, SHORTNAME_EXTENSION = 3 };

typedef struct {
	char base[SHORTNAME_BASE + 1];
	char extension[SHORTNAME_EXTENSION + 1];
} shortname;

typedef struct {
	bool (*allowed)(unsigned char character);
	bool folder_extension;
} shortname_medium;

bool shortname_exact(const shortname_medium* medium, const char* name,
					 size_t length, bool folder, shortname* out);
bool shortname_mapped(const shortname_medium* medium, const char* name,
					  size_t length, bool folder,
					  bool (*taken)(void* context, const shortname* candidate),
					  void* context, shortname* out);

#endif
