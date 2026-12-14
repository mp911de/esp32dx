#include "text-match.h"

#include <string.h>

int text_contains(const TextScreen* screen, const char* text) {
	for (int y = 0; y < screen->height; y++) {
		if (strstr(screen->rows[y], text) != NULL) {
			return 1;
		}
	}
	return 0;
}

int text_contains_line(const TextScreen* screen, const char* text) {
	size_t length = strlen(text);
	if (length > (size_t)screen->width) {
		return 0;
	}
	for (int y = 0; y < screen->height; y++) {
		const char* row = screen->rows[y];
		if (strncmp(row, text, length) == 0 &&
			strspn(row + length, " ") == (size_t)screen->width - length) {
			return 1;
		}
	}
	return 0;
}
