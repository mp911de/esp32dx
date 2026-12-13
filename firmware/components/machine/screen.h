#ifndef ESP386DX_MACHINE_SCREEN_H
#define ESP386DX_MACHINE_SCREEN_H

#include "pc.h"

enum { WIDTH = 720, HEIGHT = 480, COLUMNS = 160, ROWS = 100 };

typedef struct TextScreen {
	char rows[ROWS][COLUMNS + 1];
	int width;
	int height;
} TextScreen;

void capture_text(PC* pc, const uint32_t* pixels, TextScreen* screen);
void capture_text_sized(PC* pc, const uint32_t* pixels, int canvas_width,
						int canvas_height, TextScreen* screen);
int contains(const TextScreen* screen, const char* text);
int contains_line(const TextScreen* screen, const char* text);
size_t screen_utf8(const char* row, size_t length, char* out, size_t capacity);

#endif
