#include "input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LOG = 4096 };

static char log_text[LOG];
static int mouse_events;

static void key(void* context, int code, bool down) {
	(void)context;
	size_t used = strlen(log_text);
	snprintf(log_text + used, LOG - used, "%s%d ", down ? "" : "-", code);
}

static void mouse(void* context, int dx, int dy, int wheel, unsigned buttons) {
	(void)context;
	size_t used = strlen(log_text);
	snprintf(log_text + used, LOG - used, "m%d,%d,%d,%u ", dx, dy, wheel,
			 buttons);
	mouse_events++;
}

static int failures;

static void expect(const char* name, const char* wanted) {
	if (strcmp(log_text, wanted) != 0) {
		printf("FAIL %s\n  wanted: %s\n  got:    %s\n", name, wanted, log_text);
		failures++;
	} else {
		printf("ok   %s\n", name);
	}
	log_text[0] = '\0';
	mouse_events = 0;
}

static void check(const char* name, int condition) {
	printf("%s %s\n", condition ? "ok  " : "FAIL", name);
	failures += !condition;
}

static const InputSink sink = {.key = key, .mouse = mouse};

static void keyboard_tests(void) {
	InputKeyboard keyboard;
	input_keyboard_start(&keyboard, sink);
	const uint8_t shift_a[8] = {0x02, 0, 0x04};
	const uint8_t a_b[8] = {0x02, 0, 0x04, 0x05};
	const uint8_t b[8] = {0, 0, 0x05};
	const uint8_t none[8] = {0};
	const uint8_t rollover[8] = {0x02, 0, 1, 1, 1, 1, 1, 1};
	input_keyboard_report(&keyboard, shift_a, 8, 0);
	input_keyboard_report(&keyboard, shift_a, 8, 8000);
	input_keyboard_report(&keyboard, a_b, 8, 16000);
	input_keyboard_report(&keyboard, rollover, 8, 24000);
	input_keyboard_report(&keyboard, b, 8, 32000);
	input_keyboard_report(&keyboard, none, 8, 40000);
	expect("keys held across reports, rollover error ignored, releases first",
		   "42 30 48 -30 -42 -48 ");

	input_keyboard_report(&keyboard, (const uint8_t[8]){0, 0, 0x04}, 8, 0);
	for (uint64_t now = 0; now <= 1000000; now += 1000) {
		input_keyboard_repeat(&keyboard, now);
	}
	input_keyboard_report(&keyboard, none, 8, 1000000);
	input_keyboard_repeat(&keyboard, 2000000);
	expect("typematic after 500 ms every 91.743 ms, stops at release",
		   "30 30 30 30 30 30 30 -30 ");

	input_keyboard_report(&keyboard, (const uint8_t[8]){0x05, 0, 0x4C}, 8, 0);
	input_keyboard_release(&keyboard);
	input_keyboard_repeat(&keyboard, 2000000);
	expect("unplug releases every held key and stops repeat",
		   "29 56 111 -111 -29 -56 ");

	input_keyboard_report(&keyboard, (const uint8_t[8]){0, 0, 0x48}, 8, 0);
	input_keyboard_repeat(&keyboard, 2000000);
	input_keyboard_report(&keyboard, none, 8, 2000000);
	expect("Pause does not repeat", "119 -119 ");

	input_keyboard_protocol(&keyboard, INPUT_PROTOCOL_PENDING);
	check("a keyboard waiting for Boot confirmation drops reports quietly",
		  input_keyboard_report(&keyboard, shift_a, 8, 0));
	input_keyboard_protocol(&keyboard, INPUT_PROTOCOL_OTHER);
	check("a keyboard without Boot protocol is not readable",
		  !input_keyboard_report(&keyboard, shift_a, 8, 0));
	input_keyboard_protocol(&keyboard, INPUT_PROTOCOL_BOOT);
	check("a Boot report shorter than eight bytes is not readable",
		  !input_keyboard_report(&keyboard, shift_a, 7, 0));
	expect("no key arrives from an unreadable keyboard", "");

	check("PS/2 LEDs scroll num caps map to HID num caps scroll",
		  input_keyboard_leds(1) == 4 && input_keyboard_leds(2) == 1 &&
			  input_keyboard_leds(4) == 2 && input_keyboard_leds(7) == 7);
	input_keyboard_report(&keyboard, (const uint8_t[8]){0, 0, 0x66, 0x64, 0x32},
						  8, 0);
	input_keyboard_report(&keyboard, (const uint8_t[8]){0, 0, 0x03, 0x04}, 8,
						  0);
	expect("unknown usages are skipped and error reports preserve held keys",
		   "86 43 ");
	input_keyboard_report(&keyboard, none, 8, 0);
	expect("only mapped keys are released", "-86 -43 ");
}

static const uint8_t boot_mouse_descriptor[] = {
	0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00,
	0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01,
	0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05,
	0x81, 0x01, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81,
	0x25, 0x7F, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06, 0xC0, 0xC0};

static const uint8_t wheel_mouse_descriptor[] = {
	0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xA1, 0x00,
	0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x95, 0x10,
	0x75, 0x01, 0x81, 0x02, 0x05, 0x01, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F,
	0x75, 0x10, 0x95, 0x02, 0x09, 0x30, 0x09, 0x31, 0x81, 0x06, 0x15, 0x81,
	0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x09, 0x38, 0x81, 0x06, 0x05, 0x0C,
	0x0A, 0x38, 0x02, 0x95, 0x01, 0x81, 0x06, 0xC0, 0xC0};

static const uint8_t receiver_descriptor[] = {
	0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19,
	0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,
	0x81, 0x02, 0x95, 0x06, 0x75, 0x08, 0x26, 0xFF, 0x00, 0x19, 0x00,
	0x2A, 0xFF, 0x00, 0x81, 0x00, 0xC0, 0x05, 0x01, 0x09, 0x02, 0xA1,
	0x01, 0x85, 0x03, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01,
	0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95, 0x05, 0x75, 0x01, 0x81,
	0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x01, 0x05, 0x01, 0x09, 0x30,
	0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x02, 0x81,
	0x06, 0x09, 0x38, 0x95, 0x01, 0x81, 0x06, 0xC0, 0xC0};

static const uint8_t tablet_descriptor[] = {
	0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x05,
	0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03,
	0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01, 0x05,
	0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x7F, 0x75,
	0x10, 0x95, 0x02, 0x81, 0x02, 0xC0, 0xC0};

static const uint8_t push_descriptor[] = {0x05, 0x01, 0x09, 0x02, 0xA1,
										  0x01, 0xA4, 0xB4, 0xC0};

static void mouse_tests(void) {
	InputMouseLayout layout;
	InputMouse pointer;
	check("HID 1.11 appendix E.10 boot mouse descriptor parses like boot",
		  input_mouse_layout(&layout, boot_mouse_descriptor,
							 sizeof(boot_mouse_descriptor)) &&
			  memcmp(&layout, &input_boot_mouse, sizeof(layout)) == 0);
	check("16-bit wheel mouse with report ID 2 parses",
		  input_mouse_layout(&layout, wheel_mouse_descriptor,
							 sizeof(wheel_mouse_descriptor)) &&
			  layout.report_id == 2 && layout.x.offset == 16 &&
			  layout.x.size == 16 && layout.wheel.offset == 48 &&
			  layout.bits == 64);
	input_mouse_start(&pointer, sink, &layout);
	input_mouse_report(
		&pointer,
		(const uint8_t[]){2, 0x01, 0, 0x2C, 0x01, 0xFE, 0xFF, 0x01, 0}, 9,
		100000);
	input_mouse_report(&pointer, (const uint8_t[]){1, 0, 0, 5, 0, 5, 0, 0, 0},
					   9, 110000);
	expect(
		"16-bit report: button, x 300, y -2, wheel up is -1, other ID dropped",
		"m300,-2,-1,1 ");
	check("receiver with keyboard ID 1 and mouse ID 3 parses the mouse",
		  input_mouse_layout(&layout, receiver_descriptor,
							 sizeof(receiver_descriptor)) &&
			  layout.report_id == 3 && layout.wheel.size == 8);
	check("absolute tablet refused",
		  !input_mouse_layout(&layout, tablet_descriptor,
							  sizeof(tablet_descriptor)));
	check("push and pop refused", !input_mouse_layout(&layout, push_descriptor,
													  sizeof(push_descriptor)));
	check("truncated descriptor refused",
		  !input_mouse_layout(&layout, wheel_mouse_descriptor, 20));

	input_mouse_start(&pointer, sink, &input_boot_mouse);
	for (int index = 0; index < 1000; index++) {
		const uint64_t now = 1000000 + (uint64_t)index * 1000;
		input_mouse_poll(&pointer, now);
		const uint8_t buttons = index >= 500 && index < 502 ? 1 : 0;
		input_mouse_report(&pointer, (const uint8_t[3]){buttons, 1, 0xFF}, 3,
						   now);
	}
	input_mouse_poll(&pointer, 3000000);
	int dx = 0;
	int dy = 0;
	int presses = 0;
	int releases = 0;
	unsigned last = 0;
	const int events = mouse_events;
	for (char* item = strtok(log_text, " "); item; item = strtok(NULL, " ")) {
		int x = 0;
		int y = 0;
		int z = 0;
		unsigned b = 0;
		if (sscanf(item, "m%d,%d,%d,%u", &x, &y, &z, &b) == 4) {
			dx += x;
			dy += y;
			presses += b && !last;
			releases += !b && last;
			last = b;
		}
	}
	log_text[0] = '\0';
	mouse_events = 0;
	check("1000 Hz mouse for one second coalesces to at most 103 events",
		  events <= 103);
	printf("     %d events, dx %d, dy %d\n", events, dx, dy);
	check("no movement lost", dx == 1000 && dy == -1000);
	check("a two report click is never merged away",
		  presses == 1 && releases == 1);

	input_mouse_report(&pointer, (const uint8_t[3]){3, 0, 0}, 3, 5000000);
	input_mouse_release(&pointer);
	expect("unplug releases held buttons", "m0,0,0,3 m0,0,0,0 ");
}

int main(void) {
	keyboard_tests();
	mouse_tests();
	printf(failures ? "input-test FAILED\n" : "input-test passed\n");
	return failures ? 1 : 0;
}
