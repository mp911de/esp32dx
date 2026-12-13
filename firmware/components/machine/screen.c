#include "screen.h"

#include <string.h>

static unsigned int read_register(VGAState* vga, unsigned int port,
								  unsigned int index) {
	unsigned int saved = vga_ioport_read(vga, port);
	vga_ioport_write(vga, port, index);
	unsigned int value = vga_ioport_read(vga, port + 1);
	vga_ioport_write(vga, port, saved);
	return value;
}

static int visible(const uint32_t* pixels, int x, int y, int width, int height,
				   int cursor_first, int cursor_last, int stride) {
	uint32_t first = 0;
	int have_first = 0;
	for (int line = 0; line < height; line++) {
		if (line >= cursor_first && line <= cursor_last) {
			continue;
		}
		for (int column = 0; column < width; column++) {
			uint32_t pixel = pixels[(y + line) * stride + x + column];
			if (have_first && pixel != first) {
				return 1;
			}
			first = pixel;
			have_first = 1;
		}
	}
	return 0;
}

static void record_redraw(void* opaque, int x, int y, int width, int height) {
	(void)x;
	(void)y;
	(void)width;
	(void)height;
	*(int*)opaque = 1;
}

void capture_text(PC* pc, const uint32_t* pixels, TextScreen* screen) {
	capture_text_sized(pc, pixels, WIDTH, HEIGHT, screen);
}

void capture_text_sized(PC* pc, const uint32_t* pixels, int canvas_width,
						int canvas_height, TextScreen* screen) {
	memset(screen, 0, sizeof(*screen));
	VGAState* vga = pc->vga;
	int drawn = 0;
	vga_refresh(vga, record_redraw, &drawn, 1);
	if (!drawn || (read_register(vga, 0x3ce, 6) & 1)) {
		return;
	}
	unsigned int port = vga_ioport_read(vga, 0x3cc) & 1 ? 0x3d4 : 0x3b4;
	unsigned int cr[0x14];
	for (unsigned int index = 0; index < 0x14; index++) {
		cr[index] = read_register(vga, port, index);
	}
	unsigned int sequencer = read_register(vga, 0x3c4, 1);
	int cell_width = (sequencer & 1) ? 8 : 9;
	if (sequencer & 8) {
		cell_width *= 2;
	}
	int cell_height = (int)(cr[9] & 31) + 1;
	int width = (int)cr[1] + 1;
	int lines =
		(int)(cr[0x12] | ((cr[7] & 2) << 7) | ((cr[7] & 0x40) << 3)) + 1;
	int preset = (int)(cr[8] & 31);
	if (preset >= cell_height) {
		preset = 0;
	}
	int height = (lines + preset + cell_height - 1) / cell_height;
	if (width > COLUMNS || height > ROWS || width * cell_width > canvas_width ||
		lines > canvas_height) {
		return;
	}
	screen->width = width;
	screen->height = height;
	unsigned int start = (cr[0xc] << 8) | cr[0xd];
	unsigned int cursor = (cr[0xe] << 8) | cr[0xf];
	int left = (canvas_width - width * cell_width) / 2;
	int top = (canvas_height - lines) / 2;
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			unsigned int address = start * 4 + (unsigned int)y * cr[0x13] * 8 +
								   (unsigned int)x * 4;
			unsigned char character =
				(unsigned char)pc->vga_mem[address & 0x1fffe];
			int cell_top = y * cell_height - preset;
			int first = cell_top < 0 ? -cell_top : 0;
			int last =
				cell_height < lines - cell_top ? cell_height : lines - cell_top;
			int cursor_first = -1;
			int cursor_last = -1;
			if (address == cursor * 4 && !(cr[0xa] & 0x20)) {
				cursor_first = (int)(cr[0xa] & 31) - first;
				cursor_last = (int)(cr[0xb] & 31) - first;
			}
			screen->rows[y][x] =
				character != 0 && visible(pixels, left + x * cell_width,
										  top + cell_top + first, cell_width,
										  last - first, cursor_first,
										  cursor_last, canvas_width)
					? (char)character
					: ' ';
		}
	}
}

int contains(const TextScreen* screen, const char* text) {
	for (int y = 0; y < screen->height; y++) {
		if (strstr(screen->rows[y], text) != NULL) {
			return 1;
		}
	}
	return 0;
}

int contains_line(const TextScreen* screen, const char* text) {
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

static const uint16_t cp437_low[31] = {
	0x263a, 0x263b, 0x2665, 0x2666, 0x2663, 0x2660, 0x2022, 0x25d8,
	0x25cb, 0x25d9, 0x2642, 0x2640, 0x266a, 0x266b, 0x263c, 0x25ba,
	0x25c4, 0x2195, 0x203c, 0x00b6, 0x00a7, 0x25ac, 0x21a8, 0x2191,
	0x2193, 0x2192, 0x2190, 0x221f, 0x2194, 0x25b2, 0x25bc,
};

static const uint16_t cp437_high[128] = {
	0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7, 0x00ea,
	0x00eb, 0x00e8, 0x00ef, 0x00ee, 0x00ec, 0x00c4, 0x00c5, 0x00c9, 0x00e6,
	0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9, 0x00ff, 0x00d6, 0x00dc,
	0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192, 0x00e1, 0x00ed, 0x00f3, 0x00fa,
	0x00f1, 0x00d1, 0x00aa, 0x00ba, 0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc,
	0x00a1, 0x00ab, 0x00bb, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561,
	0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b,
	0x2510, 0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
	0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567, 0x2568,
	0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518,
	0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580, 0x03b1, 0x00df, 0x0393,
	0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4, 0x03a6, 0x0398, 0x03a9, 0x03b4,
	0x221e, 0x03c6, 0x03b5, 0x2229, 0x2261, 0x00b1, 0x2265, 0x2264, 0x2320,
	0x2321, 0x00f7, 0x2248, 0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2,
	0x25a0, 0x00a0,
};

size_t screen_utf8(const char* row, size_t length, char* out, size_t capacity) {
	size_t used = 0;
	for (size_t i = 0; i < length; i++) {
		const unsigned char byte = (unsigned char)row[i];
		const unsigned int code = byte >= 128   ? cp437_high[byte - 128]
								  : byte == 127 ? 0x2302U
								  : byte >= 32  ? byte
								  : byte > 0    ? cp437_low[byte - 1]
												: 0x20U;
		const size_t size = code < 0x80 ? 1 : code < 0x800 ? 2 : 3;
		if (used + size > capacity) {
			break;
		}
		if (size == 1) {
			out[used++] = (char)code;
		} else if (size == 2) {
			out[used++] = (char)(0xc0 | (code >> 6));
			out[used++] = (char)(0x80 | (code & 0x3f));
		} else {
			out[used++] = (char)(0xe0 | (code >> 12));
			out[used++] = (char)(0x80 | ((code >> 6) & 0x3f));
			out[used++] = (char)(0x80 | (code & 0x3f));
		}
	}
	return used;
}
