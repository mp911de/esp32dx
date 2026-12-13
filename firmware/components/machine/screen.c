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
				character >= 32 && character < 127 &&
						visible(pixels, left + x * cell_width,
								top + cell_top + first, cell_width,
								last - first, cursor_first, cursor_last,
								canvas_width)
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
