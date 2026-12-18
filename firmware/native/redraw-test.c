#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine.h"
#include "vga.h"

enum {
	SCREEN_WIDTH = 1024,
	SCREEN_HEIGHT = 480,
	MEMORY = 1 << 20,
	STEPS = 30000,
	STRING = 256
};
typedef enum { TEXT, PLANAR, CGA, CHAINED, SMALL, WIDE, VBE8, VBE16, MODES } Mode;

typedef struct {
	VGAState* vga;
	char* memory;
	uint16_t* pixels;
} Screen;

static Screen lines;
static Screen whole;
static GuestClock timers;
static Mode mode;
static uint64_t seed = 88172645463325252ULL;

static uint32_t pick(uint32_t count) {
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return (uint32_t)(seed >> 20) % count;
}

static void redrawn(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static void retrace(void* context) { (void)context; }

static Screen screen_new(void) {
	Screen screen = {.memory = calloc(1, MEMORY),
					 .pixels = calloc((size_t)SCREEN_WIDTH * SCREEN_HEIGHT,
									  sizeof(uint16_t))};
	if (screen.memory == NULL || screen.pixels == NULL) {
		exit(1);
	}
	screen.vga = vga_init(screen.memory, MEMORY, (uint8_t*)screen.pixels,
						  SCREEN_WIDTH, SCREEN_HEIGHT, &timers, retrace, NULL);
	return screen;
}

static void port(uint32_t address, uint32_t value) {
	vga_ioport_write(lines.vga, address, value);
	vga_ioport_write(whole.vga, address, value);
}

static uint32_t port_read(uint32_t address) {
	(void)vga_ioport_read(whole.vga, address);
	return vga_ioport_read(lines.vga, address);
}

static void indexed(uint32_t address, uint32_t index, uint32_t value) {
	port(address, index);
	port(address + 1, value);
}

static uint32_t indexed_read(uint32_t address, uint32_t index) {
	port(address, index);
	return port_read(address + 1);
}

static void attribute(uint32_t index, uint32_t value) {
	(void)port_read(0x3da);
	const uint32_t shown = pick(2) * 0x20;
	port(0x3c0, index | shown);
	port(0x3c0, value);
	if (!shown) {
		port(0x3c0, 0x20);
	}
}

static void vbe(uint32_t index, uint32_t value) {
	for (int i = 0; i < 2; i++) {
		VGAState* vga = i == 0 ? lines.vga : whole.vga;
		vbe_write(vga, 0, index);
		vbe_write(vga, 1, value);
	}
}

static void fill_text(void) {
	for (uint32_t i = 0; i < 0x4000; i += 2) {
		const uint16_t cell = (uint16_t)pick(0x10000);
		vga_mem_write16(lines.vga, 0x18000 + i, cell);
		vga_mem_write16(whole.vga, 0x18000 + i, cell);
	}
}

static void set_mode(Mode next) {
	mode = next;
	vbe(4, 0);
	indexed(0x3d4, 0x11, 0);
	const bool text = mode == TEXT;
	const bool cga = mode == CGA;
	const bool half = cga || mode == WIDE;
	const uint32_t bottom = mode == PLANAR || mode >= WIDE ? 479 : 399;
	static const uint32_t scan[MODES] = {0x4f, 0x40, 0xc0, 0xc0,
										 0x41, 0xc0, 0xc0, 0xc0};
	indexed(0x3d4, 0x01, half ? 39 : 79);
	indexed(0x3d4, 0x12, bottom & 0xff);
	indexed(0x3d4, 0x07, (bottom >> 8 & 1) << 1 | 0x10);
	indexed(0x3d4, 0x09, scan[mode]);
	indexed(0x3d4, 0x18, 0xff);
	indexed(0x3d4, 0x13, cga ? 20 : 40);
	indexed(0x3d4, 0x17, cga ? 0xa2 : 0xe3);
	indexed(0x3d4, 0x0c, 0);
	indexed(0x3d4, 0x0d, 0);
	indexed(0x3d4, 0x08, 0);
	attribute(0x10, text ? 0x0c : 1);
	attribute(0x12, 0x0f);
	attribute(0x13, 0);
	indexed(0x3c4, 1, half ? 9 : 1);
	indexed(0x3c4, 2, text ? 3 : 0x0f);
	indexed(0x3c4, 4, mode == CHAINED ? 0x0e : text || cga ? 2 : 6);
	const bool bytes = mode == CHAINED || mode == SMALL;
	indexed(0x3ce, 5, text ? 0x10 : cga ? 0x30 : bytes ? 0x40 : 0);
	indexed(0x3ce, 6, text ? 0x0e : cga ? 0x0f : 5);
	indexed(0x3ce, 8, 0xff);
	indexed(0x3ce, 1, 0);
	indexed(0x3ce, 3, 0);
	port(0x3c2, 0x67);
	port(0x3c6, 0xff);
	for (uint32_t i = 0; i < 16; i++) {
		attribute(i, i);
	}
	if (text) {
		fill_text();
	}
	if (mode >= VBE8) {
		vbe(1, 640);
		vbe(2, 400);
		vbe(3, mode == VBE8 ? 8 : 16);
		vbe(4, 0x41);
	}
}

static void fill(const Screen* screen, uint32_t address, uint8_t value,
				 uint32_t length) {
	if (screen == &lines &&
		vga_mem_fill(screen->vga, address, value, length)) {
		return;
	}
	for (uint32_t i = 0; i < length; i++) {
		vga_mem_write(screen->vga, address + i, value);
	}
}

static void write_memory(uint32_t address) {
	uint8_t bytes[STRING];
	for (size_t i = 0; i < sizeof(bytes); i++) {
		bytes[i] = (uint8_t)pick(256);
	}
	uint32_t word;
	memcpy(&word, bytes, sizeof(word));
	const uint32_t kind = pick(6);
	const int length = 4 * (int)pick(STRING / 4);
	const uint32_t linear = pick(MEMORY - STRING);
	for (int i = 0; i < 2; i++) {
		const Screen* screen = i == 0 ? &lines : &whole;
		switch (kind) {
			case 0:
				vga_mem_write(screen->vga, address, bytes[0]);
				break;
			case 1:
				vga_mem_write16(screen->vga, address, (uint16_t)word);
				break;
			case 2:
				vga_mem_write32(screen->vga, address, word);
				break;
			case 3:
				(void)vga_mem_write_string(screen->vga, address, bytes, length);
				break;
			case 4:
				fill(screen, address, bytes[0], 1 + length * 8u);
				break;
			default:
				memcpy(screen->memory + linear, bytes, sizeof(bytes));
				vga_mark(screen->vga, linear, sizeof(bytes));
				break;
		}
	}
}

static void write_font(void) {
	const uint32_t address = pick(0x2000) * 4;
	const uint8_t shape = (uint8_t)pick(256);
	indexed(0x3c4, 2, 4);
	indexed(0x3c4, 4, 6);
	indexed(0x3ce, 5, 0);
	indexed(0x3ce, 6, 4);
	vga_mem_write(lines.vga, address / 4, shape);
	vga_mem_write(whole.vga, address / 4, shape);
	indexed(0x3c4, 2, 3);
	indexed(0x3c4, 4, 2);
	indexed(0x3ce, 5, 0x10);
	indexed(0x3ce, 6, 0x0e);
}

static void change_register(void) {
	const bool text = mode == TEXT;
	uint32_t cursor;
	switch (pick(28)) {
		case 0:
			indexed(0x3d4, 0x0c, pick(mode == TEXT ? 4 : 64));
			break;
		case 1:
			indexed(0x3d4, 0x0d, pick(256));
			break;
		case 2:
			indexed(0x3d4, 0x0a + pick(2), pick(16));
			break;
		case 3:
			cursor = (indexed_read(0x3d4, 0x0c) << 8 |
					  indexed_read(0x3d4, 0x0d)) + pick(2000);
			indexed(0x3d4, 0x0e, cursor >> 8 & 0xff);
			indexed(0x3d4, 0x0f, cursor & 0xff);
			break;
		case 4:
			indexed(0x3d4, 0x08, pick(16));
			break;
		case 5:
			indexed(0x3d4, 0x18, pick(256));
			indexed(0x3d4, 0x07, 2);
			break;
		case 6:
			indexed(0x3d4, 0x13, 20 + pick(60));
			break;
		case 7:
			attribute(pick(16), pick(64));
			break;
		case 8:
			attribute(0x13, pick(8));
			break;
		case 9:
			attribute(0x12, pick(16));
			break;
		case 10:
			attribute(0x14, pick(16));
			break;
		case 11:
			attribute(0x10, pick(256) & ~0x40U);
			break;
		case 12:
			port(0x3c6, pick(2) ? 0xff : pick(256));
			break;
		case 13:
			port(0x3c8, pick(256));
			for (int i = 0; i < 3; i++) {
				port(0x3c9, pick(64));
			}
			break;
		case 14:
			(void)port_read(0x3da);
			port(0x3c0, pick(3) ? 0x20 : 0);
			break;
		case 15:
			indexed(0x3c4, 3, pick(64));
			break;
		case 16:
			indexed(0x3c4, 2, pick(16));
			break;
		case 17:
			indexed(0x3ce, pick(5), pick(16));
			break;
		case 18:
			indexed(0x3ce, 8, pick(2) ? 0xff : pick(256));
			break;
		case 19:
			indexed(0x3ce, 5, (indexed_read(0x3ce, 5) & 0x70) | pick(4));
			break;
		case 20:
			vbe(5 + 3 * pick(2) + pick(2), pick(64));
			break;
		case 21:
			indexed(0x3d4, 0x14, pick(32));
			break;
		case 22:
			indexed(0x3d4, 0x17, pick(2) ? 0xe3 : 0xa2);
			break;
		case 23:
			indexed(0x3c4, 1,
					(indexed_read(0x3c4, 1) & ~9U) |
						(text ? pick(2) : pick(2) * 8));
			break;
		case 24:
			if (!text) {
				indexed(0x3ce, 5,
						(indexed_read(0x3ce, 5) & 0x13) | pick(4) << 5);
			}
			break;
		case 25:
			vbe(4, mode >= VBE8 ? pick(2) * 0x41 | pick(2) * 0x20
								: pick(2) * 0x20);
			break;
		case 26:
			indexed(0x3ce, 6, indexed_read(0x3ce, 6) ^ pick(2));
			break;
		default:
			if (mode == CGA || mode == PLANAR) {
				attribute(0x12, 1);
			}
			port(0x3d8, pick(2) * 4);
			break;
	}
}

static void act(void) {
	const uint32_t what = pick(40);
	if (what == 0) {
		set_mode((Mode)pick(MODES));
	} else if (what < 24) {
		const bool high = mode == TEXT || mode == CGA;
		const uint32_t address =
			(high ? 0x18000 + pick(0x4000) : pick(0x10000)) & ~3U;
		(void)vga_mem_read(lines.vga, address);
		(void)vga_mem_read(whole.vga, address);
		write_memory(address);
	} else if (what == 24 && mode == TEXT) {
		write_font();
	} else {
		change_register();
	}
}

int main(int argc, char** argv) {
	const uint32_t most = argc == 2 ? (uint32_t)strtoul(argv[1], NULL, 10) : 0;
	if (most == 0) {
		fprintf(stderr, "usage: redraw-test MOST-CHANGES-PER-PICTURE\n");
		return 2;
	}
	lines = screen_new();
	whole = screen_new();
	unsigned int drawn = 0;
	const size_t bytes = (size_t)SCREEN_WIDTH * SCREEN_HEIGHT * sizeof(uint16_t);
	for (unsigned int step = 0; step < STEPS; step++) {
		for (uint32_t i = pick(most); i > 0; i--) {
			act();
		}
		machine_clock_wait(machine_clock_us() + pick(60000));
		if (vga_changed(lines.vga)) {
			vga_refresh(lines.vga, redrawn, NULL, 0);
			drawn++;
		}
		vga_refresh(whole.vga, redrawn, NULL, 1);
		if (memcmp(lines.memory, whole.memory, MEMORY) != 0) {
			printf("FAIL step %u: a fill left other bytes than single writes\n",
				   step);
			return 1;
		}
		if (memcmp(lines.pixels, whole.pixels, bytes) != 0) {
			size_t at = 0;
			while (lines.pixels[at] == whole.pixels[at]) {
				at++;
			}
			printf("FAIL step %u: line %zu, dot %zu of mode %d is not what "
				   "a full redraw shows\n",
				   step, at / SCREEN_WIDTH, at % SCREEN_WIDTH, mode);
			return 1;
		}
	}
	printf("ok   %d pictures after up to %u changes equal a full redraw, "
		   "%u of them drawn\n",
		   STEPS, most - 1, drawn);
	return 0;
}
