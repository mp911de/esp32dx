#pragma once

enum { WIDTH = 720, HEIGHT = 480, COLUMNS = 160, ROWS = 100 };

typedef struct TextScreen {
	char rows[ROWS][COLUMNS + 1];
	int width;
	int height;
} TextScreen;
