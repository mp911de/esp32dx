#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"
#include "vga-text.h"

enum { STATES = 2000, TEXT_BYTES = 0x20000, FONT_BYTES = 0x40000 };

static void redraw(void* opaque, int x, int y, int width, int height) {
	(void)opaque;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static unsigned int read_register(VGAState* vga, unsigned int port,
								  unsigned int index) {
	unsigned int saved = vga_ioport_read(vga, port);
	vga_ioport_write(vga, port, index);
	unsigned int value = vga_ioport_read(vga, port + 1);
	vga_ioport_write(vga, port, saved);
	return value;
}

static int visible(const uint16_t* pixels, int x, int y, int width, int height,
				   int cursor_first, int cursor_last, int stride) {
	uint16_t first = 0;
	int have_first = 0;
	for (int line = 0; line < height; line++) {
		if (line >= cursor_first && line <= cursor_last) {
			continue;
		}
		for (int column = 0; column < width; column++) {
			uint16_t pixel = pixels[(y + line) * stride + x + column];
			if (have_first && pixel != first) {
				return 1;
			}
			first = pixel;
			have_first = 1;
		}
	}
	return 0;
}

static void pixel_text(PC* pc, const uint16_t* pixels, int canvas_width,
					   int canvas_height, bool shown, TextScreen* screen) {
	memset(screen, 0, sizeof(*screen));
	VGAState* vga = pc->vga;
	vga_refresh(vga, redraw, NULL, 1);
	if (!shown) {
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

static unsigned int below(unsigned int limit) {
	return (unsigned int)rand() % limit;
}

static void set(VGAState* vga, unsigned int port, unsigned int index,
				unsigned int value) {
	vga_ioport_write(vga, port, index);
	vga_ioport_write(vga, port + 1, value);
}

static void set_attribute(VGAState* vga, unsigned int index,
						  unsigned int value) {
	(void)vga_ioport_read(vga, 0x3da);
	vga_ioport_write(vga, 0x3c0, index);
	vga_ioport_write(vga, 0x3c0, value);
}

static void fill_memory(char* memory) {
	for (int i = 0; i < TEXT_BYTES; i += 4) {
		memory[i] = (char)below(256);
		memory[i + 1] = (char)(below(3) ? below(256) : 7);
	}
	for (int i = 2; i < FONT_BYTES; i += 4) {
		memory[i] = (char)below(256);
	}
	for (int glyph = 0; glyph < 8 * 256; glyph++) {
		const unsigned int kind = below(6);
		if (kind < 2) {
			for (int line = 0; line < 32; line++) {
				memory[glyph * 128 + line * 4 + 2] = (char)(kind ? 255 : 0);
			}
		}
	}
}

static bool random_state(PC* pc) {
	VGAState* vga = pc->vga;
	fill_memory(pc->vga_mem);
	set(vga, 0x3c4, 1, below(2) | (below(8) ? 0 : 8));
	set(vga, 0x3c4, 3, below(64));
	set(vga, 0x3d4, 0x11, 0);
	set(vga, 0x3d4, 1, below(2) ? 79 : 39);
	set(vga, 0x3d4, 7, 0x1f);
	set(vga, 0x3d4, 8, below(2) ? 0 : below(16));
	set(vga, 0x3d4, 9, below(2) ? 15 : 7 + below(9));
	set(vga, 0x3d4, 0x0a, below(64));
	set(vga, 0x3d4, 0x0b, below(32));
	set(vga, 0x3d4, 0x0c, 0);
	set(vga, 0x3d4, 0x0d, below(256));
	set(vga, 0x3d4, 0x0e, below(4));
	set(vga, 0x3d4, 0x0f, below(256));
	set(vga, 0x3d4, 0x12, 0x8f);
	set(vga, 0x3d4, 0x13, 20 + below(40));
	set(vga, 0x3d4, 0x14, below(32));
	const bool graphics = below(12) == 0;
	set(vga, 0x3ce, 6, graphics ? 0x0f : 0x0e);
	for (unsigned int i = 0; i < 16; i++) {
		set_attribute(vga, i, below(4) ? i : below(64));
	}
	set_attribute(vga, 0x10, below(4) << 2);
	vga_ioport_write(vga, 0x3c8, 0);
	for (int i = 0; i < 768; i++) {
		vga_ioport_write(vga, 0x3c9, below(64));
	}
	const bool blank = below(12) == 0;
	(void)vga_ioport_read(vga, 0x3da);
	vga_ioport_write(vga, 0x3c0, blank ? 0 : 0x20);
	if (below(2)) {
		machine_clock_wait(machine_clock_us() + 140000);
	}
	return !graphics && !blank;
}

int main(void) {
	const PCConfig config = {.mem_size = 16 * 1024 * 1024,
							 .vga_mem_size = 2 * 1024 * 1024,
							 .width = WIDTH,
							 .height = HEIGHT,
							 .cpu_gen = 3};
	uint16_t* pixels = bigmalloc(WIDTH * HEIGHT * sizeof(*pixels));
	GuestClock clock = {0};
	PC* pc = pc_new(redraw, NULL, (uint8_t*)pixels, (PCConfig*)&config, &clock);
	static TextScreen drawn;
	static TextScreen read;
	long visible_cells = 0;
	long hidden_cells = 0;
	srand(1);
	for (int state = 0; state < STATES; state++) {
		const bool shown = random_state(pc);
		pixel_text(pc, pixels, WIDTH, HEIGHT, shown, &drawn);
		capture_text(pc, WIDTH, HEIGHT, &read);
		if (memcmp(&drawn, &read, sizeof(drawn)) != 0) {
			fprintf(stderr,
					"FAIL screen text: state %d reads differently from video "
					"memory than from the picture\n",
					state);
			return 1;
		}
		for (int y = 0; y < drawn.height; y++) {
			for (int x = 0; x < drawn.width; x++) {
				const bool blank = drawn.rows[y][x] == ' ';
				hidden_cells += blank;
				visible_cells += !blank;
			}
		}
	}
	if (visible_cells == 0 || hidden_cells == 0) {
		fprintf(stderr, "FAIL screen text: the states show only one case\n");
		return 1;
	}
	printf(
		"ok   screen text from video memory matches the picture in %d states, "
		"%ld visible and %ld hidden characters\n",
		STATES, visible_cells, hidden_cells);
	return 0;
}
