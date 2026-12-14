#include "shortname.h"

#include <stdio.h>
#include <string.h>

enum { MAX_TAIL = 9999999 };

static size_t split(const shortname_medium* medium, const char* name,
					size_t length, bool folder) {
	if (folder && !medium->folder_extension) {
		return length;
	}
	for (size_t i = length; i > 0; i--) {
		if (name[i - 1] == '.') {
			return i - 1;
		}
	}
	return length;
}

static bool copy_exact(const shortname_medium* medium, const char* from,
					   size_t length, char* to, size_t capacity) {
	if (length > capacity) {
		return false;
	}
	for (size_t i = 0; i < length; i++) {
		if (!medium->allowed((unsigned char)from[i])) {
			return false;
		}
		to[i] = from[i];
	}
	to[length] = '\0';
	return true;
}

static size_t copy_mapped(const shortname_medium* medium, const char* from,
						  size_t length, char* to, size_t capacity) {
	const size_t written = length < capacity ? length : capacity;
	for (size_t i = 0; i < written; i++) {
		to[i] = medium->allowed((unsigned char)from[i]) ? from[i] : '_';
	}
	to[written] = '\0';
	return written;
}

static bool device(const char* base) {
	static const char* const DEVICES[] = {"AUX",  "CON",  "NUL",  "PRN",
										  "COM1", "COM2", "COM3", "COM4",
										  "LPT1", "LPT2", "LPT3"};
	for (size_t i = 0; i < sizeof DEVICES / sizeof DEVICES[0]; i++) {
		if (strcmp(base, DEVICES[i]) == 0) {
			return true;
		}
	}
	return false;
}

bool shortname_exact(const shortname_medium* medium, const char* name,
					 size_t length, bool folder, shortname* out) {
	const size_t base_length = split(medium, name, length, folder);
	shortname result;
	if (base_length == 0 ||
		!copy_exact(medium, name, base_length, result.base, SHORTNAME_BASE) ||
		device(result.base)) {
		return false;
	}
	if (base_length == length) {
		result.extension[0] = '\0';
	} else if (base_length + 1 == length ||
			   !copy_exact(medium, name + base_length + 1,
						   length - base_length - 1, result.extension,
						   SHORTNAME_EXTENSION)) {
		return false;
	}
	*out = result;
	return true;
}

bool shortname_mapped(const shortname_medium* medium, const char* name,
					  size_t length, bool folder,
					  bool (*taken)(void* context, const shortname* candidate),
					  void* context, shortname* out) {
	const size_t base_length = split(medium, name, length, folder);
	const size_t extension = base_length < length ? base_length + 1 : length;
	const size_t stem_length =
		copy_mapped(medium, name, base_length, out->base, SHORTNAME_BASE);
	(void)copy_mapped(medium, name + extension, length - extension,
					  out->extension, SHORTNAME_EXTENSION);
	for (int tail = 1; tail <= MAX_TAIL; tail++) {
		char suffix[SHORTNAME_BASE + 1];
		const int suffix_length = snprintf(suffix, sizeof suffix, "~%d", tail);
		if (suffix_length < 0) {
			break;
		}
		const size_t keep = stem_length < SHORTNAME_BASE - (size_t)suffix_length
								? stem_length
								: SHORTNAME_BASE - (size_t)suffix_length;
		shortname candidate;
		memcpy(candidate.base, out->base, keep);
		memcpy(candidate.base + keep, suffix, (size_t)suffix_length + 1);
		memcpy(candidate.extension, out->extension, sizeof candidate.extension);
		if (!taken(context, &candidate)) {
			*out = candidate;
			return true;
		}
	}
	return false;
}
