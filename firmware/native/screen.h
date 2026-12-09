#ifndef ESP386DX_NATIVE_SCREEN_H
#define ESP386DX_NATIVE_SCREEN_H

#include "pc.h"

enum { WIDTH = 720, HEIGHT = 480, COLUMNS = 160, ROWS = 100 };

typedef struct {
	char rows[ROWS][COLUMNS + 1];
	int width;
	int height;
} TextScreen;

void capture_text(PC* pc, const uint32_t* pixels, TextScreen* screen);
int contains(const TextScreen* screen, const char* text);
int contains_line(const TextScreen* screen, const char* text);

#endif
