#include <stdio.h>
#include <stdlib.h>

#include "vga.c"

enum { MEMORY = 0x80000, WIDTH = 800, HEIGHT = 480, PAGE = 4096 };

static uint32_t now;

uint32_t get_uticks(void) {
	return now;
}

void bart_count_flip(void) {}

static uint32_t random_state = 0x2545f491;

static uint32_t pick(uint32_t count) {
	random_state ^= random_state << 13;
	random_state ^= random_state >> 17;
	random_state ^= random_state << 5;
	return (random_state >> 3) % count;
}

static VGAState *quick, *bytes;

static void drawn(void* context, int x, int y, int w, int h) {}

static void out(uint32_t port, uint32_t value) {
	vga_ioport_write(quick, port, value);
	vga_ioport_write(bytes, port, value);
}

static void sequencer(uint32_t index, uint32_t value) {
	out(0x3c4, index);
	out(0x3c5, value);
}

static void graphics(uint32_t index, uint32_t value) {
	out(0x3ce, index);
	out(0x3cf, value);
}

static void bank(uint32_t value) {
	vbe_write(quick, 0, VBE_DISPI_INDEX_BANK);
	vbe_write(bytes, 0, VBE_DISPI_INDEX_BANK);
	vbe_write(quick, 1, value);
	vbe_write(bytes, 1, value);
}

static void refresh(void) {
	vga_refresh(quick, drawn, NULL, 0);
	vga_refresh(bytes, drawn, NULL, 0);
}

static void plain(void) {
	out(0x3c2, 0x63);
	sequencer(VGA_SEQ_PLANE_WRITE, 1 + pick(15));
	sequencer(VGA_SEQ_MEMORY_MODE, 6);
	static const uint8_t values[] = {0, 0, 0, 0, 0, 0x40, 5, 15, 0xff};
	for (uint32_t k = 0; k < sizeof values; k++) {
		graphics(k, values[k]);
	}
}

static void change(void) {
	if (pick(2)) {
		plain();
	}
	switch (pick(14)) {
		case 0:
			sequencer(VGA_SEQ_MEMORY_MODE, pick(16));
			break;
		case 1:
			graphics(VGA_GFX_SR_VALUE, pick(16));
			break;
		case 2:
			graphics(VGA_GFX_SR_ENABLE, pick(16));
			break;
		case 3:
			graphics(VGA_GFX_DATA_ROTATE, pick(32));
			break;
		case 4:
			graphics(VGA_GFX_PLANE_READ, pick(4));
			break;
		case 5:
		case 6:
			graphics(VGA_GFX_MODE, pick(128));
			break;
		case 7:
			graphics(VGA_GFX_MISC, pick(16));
			break;
		case 8:
			graphics(VGA_GFX_BIT_MASK, pick(256));
			break;
		case 9:
			out(0x3c2, pick(256));
			break;
		case 10:
			bank(pick(8));
			break;
		case 11:
			out(0x3c0, pick(2) << 5);
			out(0x3c0, 0);
			refresh();
			break;
		default:
			sequencer(VGA_SEQ_PLANE_WRITE, pick(16));
	}
}

static void by_bytes(uint32_t at, uint32_t value, uint32_t size) {
	for (uint32_t i = 0; i < size; i++) {
		write_planes(bytes, at + i, value >> i * 8, 1);
	}
}

static uint32_t strings, blocks, quick_reads, single;

static void access(void) {
	static uint8_t text[PAGE];
	const bool chained = quick->window.sr[VGA_SEQ_MEMORY_MODE] & VGA_SR04_CHN_4M;
	const uint32_t kind = pick(7), value = pick(1 << 29) * 9;
	uint32_t at = pick(0x20000), size = 1 + pick(200);
	if (chained) {
		at &= ~3u;
	}
	if (size > PAGE - at % PAGE) {
		size = PAGE - at % PAGE;
	}
	switch (kind) {
		case 0:
			by_bytes(at, value, 1);
			if (at < quick->window.one) {
				single++;
				quick->vga_ram[quick->window.spot - quick->window.cells + 4 * at] = value;
				quick->window.marks[at >> (VGA_PIECE_SHIFT - 2)] = 1;
			} else {
				vga_mem_write(quick, at, value);
			}
			break;
		case 1:
			by_bytes(at, value, 2);
			vga_mem_write16(quick, at, value);
			break;
		case 2:
			by_bytes(at, value, 4);
			vga_mem_write32(quick, at, value);
			break;
		case 3:
			for (uint32_t i = 0; i < size; i++) {
				text[i] = pick(256);
				write_planes(bytes, at + i, text[i], 1);
			}
			strings += !chained && at < 0x10000;
			if (vga_mem_write_string(quick, at, text, size)) {
				blocks += !chained && at < 0x10000;
			} else {
				for (uint32_t i = 0; i < size; i++) {
					vga_mem_write(quick, at + i, text[i]);
				}
			}
			break;
		case 4:
			for (uint32_t i = 0; i < size; i++) {
				write_planes(bytes, at + i, value, 1);
			}
			if (!vga_mem_fill(quick, at, value, size)) {
				for (uint32_t i = 0; i < size; i++) {
					vga_mem_write(quick, at + i, value);
				}
			}
			break;
		default:
			bytes->window.read = 0;
			quick_reads += at < quick->window.read;
			if (vga_mem_read(quick, at) != vga_mem_read(bytes, at)) {
				printf("a read of %05x differs\n", at);
				exit(1);
			}
	}
}

static VGAState* start(void) {
	static GuestClock clock;
	return vga_init(calloc(1, MEMORY), MEMORY, calloc(1, WIDTH * HEIGHT * 2), WIDTH, HEIGHT, &clock, NULL, NULL);
}

static void compare(const char* when, uint32_t round) {
	const bool memory = !memcmp(quick->vga_ram, bytes->vga_ram, MEMORY), latch = quick->window.latch == bytes->window.latch,
			   marks = !memcmp(quick->window.marks, bytes->window.marks, sizeof quick->window.marks),
			   whole = quick->redraw_whole == bytes->redraw_whole;
	if (!memory || !latch || !marks || !whole) {
		printf("%s, round %u: planes %d, latch %d, marks %d, whole picture %d\n", when, round, memory, latch, marks, whole);
		exit(1);
	}
}

static GuestClock picture_clock;
static uint16_t picture_pixels[WIDTH * HEIGHT];
enum { MIDDLE = HEIGHT / 2 * WIDTH + WIDTH / 2 };

static void screen_register(VGAState* vga, uint32_t index, uint32_t value) {
	vga_ioport_write(vga, 0x3d4, index);
	vga_ioport_write(vga, 0x3d5, value);
}

static void fill_page(VGAState* vga, uint32_t at, uint8_t color) {
	for (uint32_t i = 0; i < 0x4000; i++) {
		vga_mem_write(vga, at + i, color);
	}
}

static VGAState* mode_y(void) {
	static const uint8_t timing[] = {0x5f, 0x4f, 0x50, 0x82, 0x54, 0x80, 0xbf, 0x1f, 0, 0x41, 0, 0, 0,
									 0, 0, 0, 0x9c, 0x0e, 0x8f, 0x28, 0, 0x96, 0xb9, 0xe3, 0xff};
	static const uint8_t registers[][3] = {{0xc4, 4, 6}, {0xc4, 2, 15}, {0xce, 5, 0x40}, {0xce, 6, 5}, {0xce, 8, 255}, {0xd4, 0x11, 0}};
	picture_clock = (GuestClock){.now = 1000000};
	VGAState* vga = vga_init(calloc(1, MEMORY), MEMORY, (char*)picture_pixels, WIDTH, HEIGHT, &picture_clock, NULL, NULL);
	vga_ioport_write(vga, 0x3c2, 0x63);
	for (uint32_t i = 0; i < sizeof registers / sizeof *registers; i++) {
		vga_ioport_write(vga, 0x300 + registers[i][0], registers[i][1]);
		vga_ioport_write(vga, 0x301 + registers[i][0], registers[i][2]);
	}
	for (uint32_t i = 0; i < sizeof timing; i++) {
		screen_register(vga, i, timing[i]);
	}
	vga_ioport_read(vga, 0x3da);
	for (uint32_t i = 0; i < 16; i++) {
		vga_ioport_write(vga, 0x3c0, i);
		vga_ioport_write(vga, 0x3c0, i);
	}
	vga_ioport_write(vga, 0x3c0, 0x10);
	vga_ioport_write(vga, 0x3c0, 0x41);
	vga_ioport_write(vga, 0x3c0, 0x20);
	vga_ioport_write(vga, 0x3c8, 0);
	for (uint32_t i = 0; i < 768; i++) {
		vga_ioport_write(vga, 0x3c9, i / 3 & 63);
	}
	return vga;
}

static uint32_t report(const char* what, bool good) {
	printf("%s: %s\n", what, good ? "ok" : "wrong");
	return !good;
}

static uint32_t hidden_page(void) {
	VGAState* vga = mode_y();
	vga_refresh(vga, drawn, NULL, 1);
	fill_page(vga, 0x4000, 7);
	const bool hidden = vga_changed(vga);
	fill_page(vga, 0, 7);
	return report("a write to a hidden page leaves the picture unchanged", !hidden && vga_changed(vga));
}

static uint32_t later_picture(void) {
	VGAState* vga = mode_y();
	fill_page(vga, 0, 9);
	vga_take(vga, 1);
	vga_paint(vga, drawn, NULL);
	const uint16_t before = picture_pixels[MIDDLE];
	fill_page(vga, 0, 21);
	vga_take(vga, 0);
	vga_ioport_write(vga, 0x3c8, 21);
	for (uint32_t i = 0; i < 3; i++) {
		vga_ioport_write(vga, 0x3c9, 63);
	}
	vga_paint(vga, drawn, NULL);
	const uint16_t after = picture_pixels[MIDDLE];
	bool good = before && after && after != before && after != 0xffff && !vga_spoiled(vga);
	fill_page(vga, 0x4000, 3);
	good &= !vga_spoiled(vga);
	vga_mem_write(vga, 0, 3);
	good &= vga_spoiled(vga);
	vga_take(vga, 0);
	vga_paint(vga, drawn, NULL);
	return report("a picture painted later has the palette it was taken with and tells of writes since", good && picture_pixels[MIDDLE] != after);
}

static uint32_t pulses_seen(VGAState* vga, uint64_t late_ns) {
	uint32_t pulses = 0;
	bool was = false;
	static long ticks;
	picture_clock.counter = &ticks;
	picture_clock.ticks_per_ms = 1000;
	for (uint64_t now_ns = 2000000; now_ns < 1002000000; now_ns += 1000) {
		picture_clock.now = now_ns;
		ticks++;
		if (picture_clock.head->due + late_ns <= now_ns) {
			timer_dispatch(&picture_clock);
		}
		const bool pulse = vga_ioport_read(vga, 0x3da) & 8;
		pulses += pulse && !was;
		was = pulse;
	}
	return pulses;
}

static uint32_t late_retrace(void) {
	const uint32_t early = pulses_seen(mode_y(), 0), late = pulses_seen(mode_y(), 1900000);
	return report("a retrace is seen also when its event runs late", early >= 59 && late >= early - 1);
}

static uint32_t start_address(void) {
	VGAState* vga = mode_y();
	fill_page(vga, 0, 9);
	fill_page(vga, 0x4000, 21);
	vga_take(vga, 1);
	vga_paint(vga, drawn, NULL);
	const uint16_t first = picture_pixels[MIDDLE];
	screen_register(vga, 0x0c, 0x40);
	vga_take(vga, 0);
	vga_paint(vga, drawn, NULL);
	const uint16_t same = picture_pixels[MIDDLE];
	picture_clock.now += 17000000;
	timer_dispatch(&picture_clock);
	vga_take(vga, 0);
	vga_paint(vga, drawn, NULL);
	return report("a new start address counts from the retrace", same == first && picture_pixels[MIDDLE] != first);
}

int main(void) {
	quick = start(), bytes = start();
	for (uint32_t round = 0; round < 60000; round++) {
		change();
		if (quick->window.sr[VGA_SEQ_MEMORY_MODE] & VGA_SR04_CHN_4M) {
			sequencer(VGA_SEQ_PLANE_WRITE, 15);
		}
		for (uint32_t k = 0; k < 8; k++) {
			access();
		}
		if (round % 64 == 63) {
			compare("after random writes", round);
			memset(quick->window.marks, 0, sizeof quick->window.marks);
			memset(bytes->window.marks, 0, sizeof bytes->window.marks);
		}
	}
	bank(0);
	uint32_t wrong = 0;
	for (uint32_t plane = 0; plane < 4; plane++) {
		plain();
		sequencer(VGA_SEQ_PLANE_WRITE, 1 << plane);
		uint8_t text[80];
		memset(text, 0x5a + plane, sizeof text);
		wrong += !vga_mem_write_string(quick, 0x1000, text, sizeof text);
		wrong += quick->vga_ram[0x4000 + plane] != 0x5a + plane;
	}
	printf("VGA writes: planes, latches and marks equal, %u of %u runs as blocks, %u wrong\n", blocks, strings, wrong);
	wrong += hidden_page();
	wrong += later_picture();
	wrong += late_retrace();
	wrong += start_address();
	return wrong != 0 || !quick_reads || !single;
}
