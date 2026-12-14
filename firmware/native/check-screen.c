#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cp437.h"
#include "machine-core.h"
#include "text-match.h"
#include "text-stream.h"
#include "vga-text.h"

static void redraw(void* opaque, int x, int y, int width, int height) {
	(void)opaque;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static void check(PC* pc, uint32_t* pixels, TextScreen* screen,
				  const char* name, int expected) {
	capture_text(pc, pixels, screen);
	int actual = text_contains(screen, "A:\\>");
	printf("%s text visibility %s: match=%d\n",
		   actual == expected ? "ok  " : "FAIL", name, actual);
	if (actual != expected) {
		exit(1);
	}
}

static void check_cmos(long memory, unsigned int expected) {
	GuestClock clock = {0};
	CMOS* cmos = cmos_init(0, NULL, NULL, &clock);
	cmos_memory(cmos, memory);
	cmos_ioport_write(cmos, 0x70, 0x17);
	unsigned int actual = cmos_ioport_read(cmos, 0x71);
	cmos_ioport_write(cmos, 0x70, 0x18);
	actual |= (unsigned int)cmos_ioport_read(cmos, 0x71) << 8;
	printf("%s CMOS installed extended memory: %u KiB\n",
		   actual == expected ? "ok  " : "FAIL", actual);
	free(cmos);
	if (actual != expected) {
		exit(1);
	}
}

static void check_floppy(void) {
	EMULINK* link = emulink_init();
	emulink_cmd_write(link, 0x100);
	if (emulink_status_read(link) != 0x40) {
		fprintf(stderr, "FAIL empty drive A detection\n");
		exit(1);
	}
	emulink_attach_floppy(link, 0, NULL);
	for (unsigned int expected = 1;; expected--) {
		emulink_cmd_write(link, 0x103);
		emulink_data_write(link, 0);
		if (emulink_status_read(link) != expected) {
			fprintf(stderr, "FAIL floppy change latch %u\n", expected);
			exit(1);
		}
		if (!expected) {
			break;
		}
	}
	free(link);
	puts("ok   empty drive A and consumed-once media change");
}

typedef struct {
	size_t bytes;
	int calls;
	int fail_at;
} Receiver;

static bool receive(void* context, const char* data, size_t length) {
	Receiver* receiver = context;
	if (!length || length > 4096 || data[length - 1] != '\n') {
		exit(1);
	}
	if (++receiver->calls == receiver->fail_at) {
		return false;
	}
	for (size_t i = 0; i < length; i++) {
		size_t offset = receiver->bytes++ % 481;
		if (data[i] != (offset == 480 ? '\n' : "\xe2\x94\x82"[offset % 3])) {
			exit(1);
		}
	}
	return true;
}

static void check_stream(void) {
	TextStream stream = {0};
	Receiver receiver = {0};
	if (!stream_text(&stream, receive, &receiver) || receiver.calls) {
		exit(1);
	}
	stream.screen.width = COLUMNS;
	stream.screen.height = ROWS;
	for (int y = 0; y < ROWS; y++) {
		memset(stream.screen.rows[y], 0xb3, COLUMNS);
	}
	if (!stream_text(&stream, receive, &receiver) || receiver.bytes != 48100) {
		exit(1);
	}
	receiver = (Receiver){.fail_at = 2};
	if (stream_text(&stream, receive, &receiver) || receiver.calls != 2) {
		exit(1);
	}
	puts("ok   48100 UTF-8 bytes in chunks up to 4096, stops on send failure");
}

int main(void) {
	check_stream();
	check_floppy();
	check_cmos(512 * 1024, 0);
	check_cmos(16 * 1024 * 1024, 15360);
	check_cmos(64 * 1024 * 1024, 64512);
	check_cmos(65 * 1024 * 1024, 65535);
	check_cmos(128 * 1024 * 1024, 65535);
	TextScreen line = {.width = 16, .height = 1};
	memset(line.rows[0], ' ', 16);
	memcpy(line.rows[0], "C:>echo DONE", sizeof("C:>echo DONE") - 1);
	if (!text_contains(&line, "DONE") || text_contains_line(&line, "DONE")) {
		return 1;
	}
	memset(line.rows[0], ' ', 16);
	memcpy(line.rows[0], "DONE", 4);
	if (!text_contains_line(&line, "DONE")) {
		return 1;
	}
	memcpy(line.rows[0] + 5, "extra", 5);
	if (text_contains_line(&line, "DONE")) {
		return 1;
	}
	printf("ok   complete text lines exclude typed commands and suffixes\n");
	PCConfig config = {.mem_size = 16 * 1024 * 1024,
					   .vga_mem_size = 2 * 1024 * 1024,
					   .width = WIDTH,
					   .height = HEIGHT,
					   .cpu_gen = 3};
	uint32_t* pixels = bigmalloc(WIDTH * HEIGHT * sizeof(*pixels));
	GuestClock clock = {0};
	PC* pc = pc_new(redraw, NULL, (uint8_t*)pixels, &config, &clock);
	TextScreen screen = {0};
	const char* text = "A:\\>";
	for (int x = 0; text[x]; x++) {
		pc->vga_mem[x * 4] = text[x];
	}
	check(pc, pixels, &screen, "text mode", 1);
	vga_ioport_write(pc->vga, 0x3ce, 6);
	vga_ioport_write(pc->vga, 0x3cf, 0x0f);
	check(pc, pixels, &screen, "graphics mode", 0);
	vga_ioport_write(pc->vga, 0x3cf, 0x0e);
	check(pc, pixels, &screen, "text restored", 1);
	vga_ioport_write(pc->vga, 0x3d4, 0x0d);
	vga_ioport_write(pc->vga, 0x3d5, 80);
	check(pc, pixels, &screen, "scrolled away", 0);
	vga_ioport_write(pc->vga, 0x3d5, 0);
	check(pc, pixels, &screen, "page restored", 1);
	(void)vga_ioport_read(pc->vga, 0x3da);
	vga_ioport_write(pc->vga, 0x3c0, 0);
	check(pc, pixels, &screen, "blanked", 0);
	(void)vga_ioport_read(pc->vga, 0x3da);
	vga_ioport_write(pc->vga, 0x3c0, 0x20);
	vga_ioport_write(pc->vga, 0x3c0, 0);
	check(pc, pixels, &screen, "unblanked", 1);
	const char cp437[] = "f\x81r \xc4\x10";
	for (int x = 0; cp437[x]; x++) {
		pc->vga_mem[320 + x * 4] = cp437[x];
		pc->vga_mem[320 + x * 4 + 1] = 0x07;
	}
	capture_text(pc, pixels, &screen);
	char utf8[32];
	const size_t size =
		cp437_to_utf8(screen.rows[1], strlen(cp437), utf8, sizeof(utf8));
	const char expected[] = "f\xc3\xbcr \xe2\x94\x80\xe2\x96\xba";
	const int same =
		size == strlen(expected) && memcmp(utf8, expected, size) == 0;
	printf("%s code page 437 text as UTF-8: %.*s\n", same ? "ok  " : "FAIL",
		   (int)size, utf8);
	if (!same) {
		return 1;
	}
	for (int x = 0; text[x]; x++) {
		pc->vga_mem[x * 4 + 1] = (char)0x87;
	}
	check(pc, pixels, &screen, "blink on", 1);
	machine_clock_wait(machine_clock_us() + 131 * 1024);
	check(pc, pixels, &screen, "blink off", 0);
	return 0;
}
