#include "vga-text.h"

#include <string.h>

static unsigned int read_register(VGAState* vga, unsigned int port,
								  unsigned int index) {
	unsigned int saved = vga_ioport_read(vga, port);
	vga_ioport_write(vga, port, index);
	unsigned int value = vga_ioport_read(vga, port + 1);
	vga_ioport_write(vga, port, saved);
	return value;
}

void capture_text(PC* pc, int canvas_width, int canvas_height,
				  TextScreen* screen) {
	memset(screen, 0, sizeof(*screen));
	VGAState* vga = pc->vga;
	if (!vga_text_shown(vga)) {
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
	uint32_t palette[16] = {0};
	vga_text_palette(vga, palette);
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			unsigned int address = start * 8 + (unsigned int)y * cr[0x13] * 16 +
								   (unsigned int)x * 8;
			unsigned char character =
				(unsigned char)pc->vga_mem[address & 0x3fffe];
			int cell_top = y * cell_height - preset;
			int first = cell_top < 0 ? -cell_top : 0;
			int last =
				cell_height < lines - cell_top ? cell_height : lines - cell_top;
			int cursor_first = -1;
			int cursor_last = -1;
			if (address == cursor * 8 && !(cr[0xa] & 0x20)) {
				cursor_first = (int)(cr[0xa] & 31);
				cursor_last = (int)(cr[0xb] & 31);
			}
			screen->rows[y][x] =
				character != 0 &&
						vga_text_visible(vga, palette, address, first, last,
										 cursor_first, cursor_last)
					? (char)character
					: ' ';
		}
	}
}
