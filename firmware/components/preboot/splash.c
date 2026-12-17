#include "splash.h"

#include <string.h>

#include "preboot.h"
#include "problem.h"

enum {
	WINDOW_X = 160,
	WINDOW_Y = 104,
	WINDOW_WIDTH = 400,
	WINDOW_HEIGHT = 192,
	TITLE_HEIGHT = 20,
	ICON = 32,
	ICON_SCALE = 2,
	GLYPH_WIDTH = 8,
	GLYPH_ADVANCE = 9,
	GLYPH_HEIGHT = 16,
	BAR_X = WINDOW_X + 28,
	BAR_Y = WINDOW_Y + 136,
	BAR_HEIGHT = 22,
	BLOCKS = 24,
	BLOCK_WIDTH = 10,
	BLOCK_HEIGHT = 16,
	BLOCK_PITCH = 12,
	BAR_WIDTH = (BLOCKS * BLOCK_PITCH) + 4,
	FIRST_YEAR = 2026,
};

enum {
	BLACK = 0x0000,
	BLUE = 0x0015,
	GREY = 0xAD55,
	DARK = 0x52AA,
	GREEN = 0x57EA,
	WHITE = 0xFFFF,
};

static const char ICON_ROWS[ICON][ICON + 1] = {
	"................................", "......gd.gd.gd.gd.gd.gd.gd......",
	"......gd.gd.gd.gd.gd.gd.gd......", "......gd.gd.gd.gd.gd.gd.gd......",
	".......kkkkkkkkkkkkkkkkkkkkk....", "......kggggggggggggggggggggk....",
	".ggg.kddddddddddddddddddddkkggg.", ".dddkgddggddddddddddddddddkkddd.",
	"....kgddggddddddddddddddddkk....", ".gggkgddddddddddddddddddddkkggg.",
	".dddkgddddddddddddddddddddkkddd.", "....kgddddGGGdGGGdGGGdddddkk....",
	".gggkgddddddGdGdGdGdddddddkkggg.", ".dddkgddddGGGdGGGdGGGdddddkkddd.",
	"....kgddddddGdGdGdGdGdddddkk....", ".gggkgddddGGGdGGGdGGGdddddkkggg.",
	".dddkgddddddddddddddddddddkkddd.", "....kgddddddddddddddddddddkk....",
	".gggkgddddddwwddwdwdddddddkkggg.", ".dddkgddddddwdwdwdwdddddddkkddd.",
	"....kgddddddwdwddwddddddddkk....", ".gggkgddddddwdwdwdwdddddddkkggg.",
	".dddkgddddddwwddwdwdddddddkkddd.", "....kgddddddddddddddddddddkk....",
	".gggkgddddddddddddddddddddkkggg.", ".dddkgddddddddddddddddddddkkddd.",
	"....kgkkkkkkkkkkkkkkkkkkkkkk....", "....kkkkkkkkkkkkkkkkkkkkkkkk....",
	"......gd.gd.gd.gd.gd.gd.gd......", "......gd.gd.gd.gd.gd.gd.gd......",
	"......gd.gd.gd.gd.gd.gd.gd......", "................................"};

extern const uint8_t vgafont16[];

typedef struct {
	uint16_t* pixels;
	size_t stride;
} Surface;

static void fill(Surface surface, int x, int y, int width, int height,
				 uint16_t colour) {
	for (int row = y; row < y + height; row++) {
		uint16_t* out = surface.pixels + ((size_t)row * surface.stride) + x;
		for (int column = 0; column < width; column++) {
			out[column] = colour;
		}
	}
}

static void write(Surface surface, int x, int y, const char* text,
				  uint16_t colour, int scale) {
	for (int index = 0; text[index] != '\0'; index++) {
		const unsigned character = (unsigned char)text[index];
		for (int row = 0; row < GLYPH_HEIGHT; row++) {
			const unsigned glyph =
				vgafont16[(character * GLYPH_HEIGHT) + (unsigned)row];
			for (int column = 0; column < GLYPH_WIDTH; column++) {
				if ((glyph & (0x80U >> column)) != 0) {
					fill(surface,
						 x + ((index * GLYPH_ADVANCE) + column) * scale,
						 y + row * scale, scale, scale, colour);
				}
			}
		}
	}
}

static uint16_t icon_colour(char code) {
	switch (code) {
		case 'g':
			return GREY;
		case 'd':
			return DARK;
		case 'G':
			return GREEN;
		case 'w':
			return WHITE;
		default:
			return BLACK;
	}
}

static void icon(Surface surface, int x, int y, int scale) {
	for (int row = 0; row < ICON; row++) {
		for (int column = 0; column < ICON; column++) {
			const char code = ICON_ROWS[row][column];
			if (code != '.') {
				fill(surface, x + column * scale, y + row * scale, scale, scale,
					 icon_colour(code));
			}
		}
	}
}

unsigned splash_years(uint32_t elapsed_ms, bool finished) {
	if (finished) {
		return SPLASH_YEARS;
	}
	const uint32_t moving =
		elapsed_ms > SPLASH_WAIT_MS ? elapsed_ms - SPLASH_WAIT_MS : 0;
	const unsigned years = (unsigned)(((uint64_t)moving * SPLASH_YEARS) /
									  (SPLASH_RUN_MS - SPLASH_WAIT_MS));
	return years < SPLASH_YEARS ? years : SPLASH_YEARS - 1;
}

void splash_draw(unsigned years, uint16_t* pixels, size_t stride) {
	const Surface surface = {pixels, stride};
	fill(surface, 0, 0, PREBOOT_WIDTH, PREBOOT_HEIGHT, BLUE);
	fill(surface, WINDOW_X, WINDOW_Y, WINDOW_WIDTH, WINDOW_HEIGHT, BLACK);
	fill(surface, WINDOW_X + 1, WINDOW_Y + 1, WINDOW_WIDTH - 2,
		 WINDOW_HEIGHT - 2, GREY);
	fill(surface, WINDOW_X + 4, WINDOW_Y + 4, WINDOW_WIDTH - 8,
		 WINDOW_HEIGHT - 8, BLACK);
	fill(surface, WINDOW_X + 5, WINDOW_Y + 5, WINDOW_WIDTH - 10, TITLE_HEIGHT,
		 BLUE);
	fill(surface, WINDOW_X + 5, WINDOW_Y + 6 + TITLE_HEIGHT, WINDOW_WIDTH - 10,
		 WINDOW_HEIGHT - 11 - TITLE_HEIGHT, WHITE);
	write(surface, WINDOW_X + (WINDOW_WIDTH / 2) - 36, WINDOW_Y + 7, "esp386dx",
		  WHITE, 1);
	icon(surface, WINDOW_X + 28, WINDOW_Y + 44, ICON_SCALE);
	write(surface, WINDOW_X + 112, WINDOW_Y + 44, "esp386dx", BLACK, 2);
	write(surface, WINDOW_X + 112, WINDOW_Y + 84, "Booting...", DARK, 1);
	fill(surface, BAR_X, BAR_Y, BAR_WIDTH, BAR_HEIGHT, BLACK);
	fill(surface, BAR_X + 1, BAR_Y + 1, BAR_WIDTH - 2, BAR_HEIGHT - 2, WHITE);
	const int blocks =
		(int)(((years * BLOCKS) + (SPLASH_YEARS / 2)) / SPLASH_YEARS);
	for (int block = 0; block < blocks; block++) {
		fill(surface, BAR_X + 3 + (block * BLOCK_PITCH), BAR_Y + 3, BLOCK_WIDTH,
			 BLOCK_HEIGHT, BLUE);
	}
	const unsigned year = FIRST_YEAR - years;
	const char digits[] = {
		(char)('0' + (year / 1000) % 10), (char)('0' + (year / 100) % 10),
		(char)('0' + (year / 10) % 10), (char)('0' + year % 10), '\0'};
	write(surface, BAR_X + BAR_WIDTH + 12, BAR_Y + 3, digits, BLACK, 1);
}

static void centered(Surface surface, int y, const char* text, uint16_t colour,
					 int scale) {
	const int width = (int)strlen(text) * GLYPH_ADVANCE * scale;
	write(surface, (PREBOOT_WIDTH - width) / 2, y, text, colour, scale);
}

void problem_draw(const Problem* problem, uint16_t* pixels, size_t stride) {
	const Surface surface = {pixels, stride};
	fill(surface, 0, 0, PREBOOT_WIDTH, PREBOOT_HEIGHT, WHITE);
	icon(surface, 312, 22, 3);
	fill(surface, 336, 52, 45, 42, DARK);
	fill(surface, 345, 55, 6, 12, WHITE);
	fill(surface, 366, 55, 6, 12, WHITE);
	fill(surface, 348, 76, 21, 3, WHITE);
	fill(surface, 345, 79, 3, 3, WHITE);
	fill(surface, 369, 79, 3, 3, WHITE);
	fill(surface, 342, 82, 3, 6, WHITE);
	fill(surface, 372, 82, 3, 6, WHITE);
	centered(surface, 137, "A problem has been detected.", BLACK, 2);
	centered(surface, 193, problem->reason, BLACK, 1);
	for (int i = 0; i < 3; i++) {
		write(surface, 108, 219 + i * 18, problem->details[i], BLUE, 1);
	}
	for (int i = 0; i < 5; i++) {
		centered(surface, 298 + i * 18, problem->footer[i], DARK, 1);
	}
}
