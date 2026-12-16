#include "input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "levels.h"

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

static const uint8_t macbook_descriptor[] = {
	0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0,
	0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
	0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01, 0x05, 0x08,
	0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
	0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x05, 0x07, 0x19,
	0x00, 0x29, 0xFF, 0x81, 0x00, 0x05, 0x0C, 0x75, 0x01, 0x95, 0x01, 0x09,
	0xB8, 0x15, 0x00, 0x25, 0x01, 0x81, 0x02, 0x05, 0xFF, 0x09, 0x03, 0x75,
	0x07, 0x95, 0x01, 0x81, 0x02, 0xC0, 0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01,
	0x85, 0x52, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x09, 0xCD,
	0x81, 0x02, 0x09, 0xB3, 0x81, 0x02, 0x09, 0xB4, 0x81, 0x02, 0x09, 0xB5,
	0x81, 0x02, 0x09, 0xB6, 0x81, 0x02, 0x81, 0x01, 0x81, 0x01, 0x81, 0x01,
	0x85, 0x09, 0x15, 0x00, 0x25, 0x01, 0x75, 0x08, 0x95, 0x01, 0x06, 0x01,
	0xFF, 0x09, 0x0B, 0xB1, 0x02, 0x75, 0x08, 0x95, 0x02, 0xB1, 0x01, 0xC0,
	0x06, 0x00, 0xFF, 0x09, 0x06, 0xA1, 0x01, 0x06, 0x00, 0xFF, 0x09, 0x06,
	0x15, 0x00, 0x26, 0xFF, 0x00, 0x75, 0x08, 0x95, 0x40, 0x85, 0x3F, 0x81,
	0x22, 0x76, 0x00, 0x40, 0x95, 0x02, 0xB1, 0x01, 0xC0};

static const uint8_t consumer_array_descriptor[] = {
	0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x03, 0x15,
	0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03,
	0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0};

static const uint8_t consumer_bits_descriptor[] = {
	0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x15, 0x00, 0x25, 0x01, 0x75,
	0x01, 0x95, 0x08, 0x09, 0xE9, 0x09, 0xEA, 0x09, 0xE2, 0x09, 0xCD,
	0x09, 0xB5, 0x09, 0xB6, 0x09, 0x6F, 0x09, 0x70, 0x81, 0x02, 0xC0};

static const uint8_t consumer_list_descriptor[] = {
	0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x15, 0x01, 0x25, 0x03, 0x75, 0x08,
	0x95, 0x01, 0x09, 0xE9, 0x09, 0xEA, 0x09, 0xE2, 0x81, 0x00, 0xC0};

static void media(InputMediaKey pressed) {
	static const char* const names[INPUT_MEDIA_KEYS] = {"B+", "B-", "V+", "V-",
														"mute"};
	size_t used = strlen(log_text);
	snprintf(log_text + used, LOG - used, "%s ", names[pressed]);
}

static const InputSink media_sink = {
	.key = key, .mouse = mouse, .media = media};

static void consumer_report(InputMedia* target, uint8_t report_id,
							uint16_t value, size_t length) {
	const uint8_t report[2] = {(uint8_t)value, (uint8_t)(value >> 8)};
	input_media_report(target, report_id, report, length, 0);
}

static void consumer_tests(void) {
	InputMediaLayout layout;
	InputMedia target;
	check("a 16 bit Consumer array with report ID 3 parses",
		  input_media_layout(&layout, consumer_array_descriptor,
							 sizeof(consumer_array_descriptor)) &&
			  layout.numbered && !layout.typing);
	input_media_start(&target, media, &layout);
	const uint16_t usages[] = {0x6F, 0x70, 0xE9, 0xEA, 0xE2, 0xCD};
	for (size_t index = 0; index < sizeof(usages) / sizeof(usages[0]);
		 index++) {
		consumer_report(&target, 3, usages[index], 2);
		consumer_report(&target, 3, usages[index], 2);
		consumer_report(&target, 3, 0, 2);
	}
	consumer_report(&target, 4, 0xE9, 2);
	consumer_report(&target, 3, 0xE9, 1);
	expect("each usage acts once, other usages, IDs and short reports do not",
		   "B+ B- V+ V- mute ");

	check("Consumer bits without report ID parse",
		  input_media_layout(&layout, consumer_bits_descriptor,
							 sizeof(consumer_bits_descriptor)) &&
			  !layout.numbered);
	input_media_start(&target, media, &layout);
	for (unsigned bit = 0; bit < 8; bit++) {
		consumer_report(&target, 0, (uint16_t)(1U << bit), 1);
	}
	consumer_report(&target, 0, 0, 1);
	consumer_report(&target, 0, 3, 1);
	expect("each bit acts once, two keys in one report both act",
		   "V+ V- mute B+ B- V+ V- ");

	check("a Consumer array with listed usages parses",
		  input_media_layout(&layout, consumer_list_descriptor,
							 sizeof(consumer_list_descriptor)));
	input_media_start(&target, media, &layout);
	consumer_report(&target, 0, 1, 1);
	consumer_report(&target, 0, 2, 1);
	consumer_report(&target, 0, 3, 1);
	expect("the value counts from the logical minimum", "V+ V- mute ");

	input_media_start(&target, media, &layout);
	consumer_report(&target, 0, 1, 1);
	for (uint64_t now = 0; now <= 1000000; now += 1000) {
		input_media_repeat(&target, now);
	}
	input_media_release(&target);
	input_media_repeat(&target, 2000000);
	expect("a held volume key repeats like a typed key, unplug stops it",
		   "V+ V+ V+ V+ V+ V+ V+ ");
	consumer_report(&target, 0, 3, 1);
	input_media_repeat(&target, 4000000);
	expect("held mute does not repeat", "mute ");

	check("a mouse has no media keys",
		  !input_media_layout(&layout, wheel_mouse_descriptor,
							  sizeof(wheel_mouse_descriptor)));
	bool survived = true;
	for (size_t length = 0; length < 13; length++) {
		survived &=
			!input_media_layout(&layout, consumer_array_descriptor, length);
	}
	check("a cut off descriptor has no media keys", survived);
}

static void apple_report(InputKeyboard* keyboard, uint8_t usage, bool fn) {
	const uint8_t report[9] = {[2] = usage, [8] = fn ? 2 : 0};
	input_keyboard_full_report(keyboard, 1, report, sizeof(report), 0);
}

static void apple_tests(void) {
	InputMediaLayout layout;
	InputKeyboard keyboard;
	check("the MacBook keyboard types in report 1 and has Fn",
		  input_media_layout(&layout, macbook_descriptor,
							 sizeof(macbook_descriptor)) &&
			  layout.typing && layout.typing_report == 1 && layout.count == 1);
	input_keyboard_start(&keyboard, media_sink);
	input_keyboard_layout(&keyboard, &layout);
	const uint8_t keys[] = {0x3A, 0x3B, 0x43, 0x44, 0x45, 0x3C, 0x04};
	for (size_t index = 0; index < sizeof(keys); index++) {
		apple_report(&keyboard, keys[index], false);
	}
	apple_report(&keyboard, 0, false);
	expect("without Fn the Guest gets F1, F2, F10, F11, F12, F3 and A",
		   "59 -59 60 -60 68 -68 87 -87 88 -88 61 -61 30 -30 ");
	for (size_t index = 0; index < sizeof(keys); index++) {
		apple_report(&keyboard, keys[index], true);
	}
	apple_report(&keyboard, 0, false);
	expect("with Fn the media keys act and stay away from the Guest",
		   "B- B+ mute V- V+ 61 -61 30 -30 ");
	apple_report(&keyboard, 0x3A, true);
	apple_report(&keyboard, 0x3A, false);
	apple_report(&keyboard, 0, false);
	expect("Fn released first leaves no F1 behind", "B- ");
	apple_report(&keyboard, 0x3A, false);
	apple_report(&keyboard, 0x3A, true);
	apple_report(&keyboard, 0, true);
	expect("Fn pressed late does not change a held F1", "59 -59 ");
	apple_report(&keyboard, 0x45, true);
	input_keyboard_release(&keyboard);
	input_keyboard_repeat(&keyboard, 2000000);
	apple_report(&keyboard, 0x45, false);
	apple_report(&keyboard, 0, false);
	expect("unplug while held stops the repeat and forgets Fn", "V+ 88 -88 ");
	input_keyboard_full_report(&keyboard, 0x3F, (const uint8_t[9]){0, 0, 4}, 9,
							   0);
	expect("another report of the keyboard types nothing", "");

	input_keyboard_start(&keyboard, media_sink);
	input_keyboard_report(&keyboard, (const uint8_t[8]){0, 0, 0x80}, 8, 0);
	input_keyboard_report(&keyboard, (const uint8_t[8]){0, 0, 0x81}, 8, 0);
	input_keyboard_report(&keyboard, (const uint8_t[8]){0, 0, 0x7F}, 8, 0);
	input_keyboard_report(&keyboard, (const uint8_t[8]){0}, 8, 0);
	expect("volume keys of the Keyboard page act in a Boot report",
		   "V+ V- mute ");
}

static const uint8_t apple_usb_descriptor[] = {
	0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29,
	0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
	0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29,
	0x05, 0x95, 0x05, 0x75, 0x01, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03,
	0x91, 0x01, 0x05, 0x07, 0x19, 0x00, 0x2A, 0xFF, 0x00, 0x95, 0x05,
	0x75, 0x08, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x81, 0x00, 0x05, 0xFF,
	0x09, 0x03, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0xC0,
};

static const uint8_t apple_usb_media_descriptor[] = {
	0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x05, 0x0C, 0x75, 0x01, 0x95, 0x01,
	0x15, 0x00, 0x25, 0x01, 0x09, 0xCD, 0x81, 0x06, 0x09, 0xB5, 0x81, 0x02,
	0x09, 0xB6, 0x81, 0x02, 0x09, 0xB8, 0x81, 0x06, 0x09, 0xE2, 0x81, 0x06,
	0x09, 0xEA, 0x81, 0x02, 0x09, 0xE9, 0x81, 0x02, 0x81, 0x01, 0xC0,
};

static const uint8_t standard_keyboard_descriptor[] = {
	0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29,
	0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
	0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01, 0x05,
	0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03,
	0x91, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05,
	0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
};

static InputKeyboardSetup detect(uint16_t vendor, uint16_t product,
								 const uint8_t* descriptor, size_t length) {
	InputKeyboardSetup setup;
	input_keyboard_detect(&setup, &(InputDevice){.vendor = vendor,
												 .product = product,
												 .descriptor = descriptor,
												 .length = length});
	return setup;
}

static void start_detected(InputKeyboard* keyboard,
						   const InputKeyboardSetup* setup) {
	input_keyboard_start(keyboard, media_sink);
	if (setup->protocol == INPUT_PROTOCOL_REPORT) {
		input_keyboard_layout(keyboard, &setup->layout);
	}
}

static void detected_report(InputKeyboard* keyboard, uint8_t usage, bool fn) {
	const uint8_t report[8] = {[2] = usage, [7] = fn ? 1 : 0};
	if (keyboard->protocol == INPUT_PROTOCOL_REPORT) {
		input_keyboard_full_report(keyboard, 0, report, sizeof(report), 0);
	} else {
		input_keyboard_report(keyboard, (const uint8_t[8]){0, 0, usage}, 8, 0);
	}
}

static void press_with_fn(InputKeyboard* keyboard, const uint8_t* usages,
						  size_t count, bool fn) {
	for (size_t index = 0; index < count; index++) {
		detected_report(keyboard, usages[index], fn);
	}
	detected_report(keyboard, 0, false);
}

static bool typing_survives(const uint8_t* descriptor, size_t length) {
	const InputKeyboardSetup setup = detect(0x05AC, 0x0221, descriptor, length);
	InputKeyboard keyboard;
	start_detected(&keyboard, &setup);
	detected_report(&keyboard, 0x04, false);
	detected_report(&keyboard, 0, false);
	const bool typed = strcmp(log_text, "30 -30 ") == 0;
	log_text[0] = '\0';
	return typed;
}

static void detect_tests(void) {
	InputKeyboard keyboard;
	const uint8_t keys[] = {0x3A, 0x3B, 0x43, 0x44, 0x45, 0x04};
	InputKeyboardSetup setup = detect(0x05AC, 0x0221, apple_usb_descriptor,
									  sizeof(apple_usb_descriptor));
	check("the Apple USB keyboard is an Apple keyboard with five key slots",
		  setup.type == INPUT_KEYBOARD_APPLE &&
			  setup.protocol == INPUT_PROTOCOL_REPORT &&
			  setup.layout.typing_keys == 5);
	start_detected(&keyboard, &setup);
	press_with_fn(&keyboard, keys, sizeof(keys), false);
	expect("without Fn its function keys reach the Guest",
		   "59 -59 60 -60 68 -68 87 -87 88 -88 30 -30 ");
	press_with_fn(&keyboard, keys, sizeof(keys), true);
	expect("with Fn its media keys act and letters still type",
		   "B- B+ mute V- V+ 30 -30 ");
	input_keyboard_full_report(
		&keyboard, 0, (const uint8_t[8]){2, 0, 4, 5, 6, 7, 8, 0}, 8, 0);
	input_keyboard_full_report(&keyboard, 0, (const uint8_t[8]){0}, 8, 0);
	expect("Shift and five keys type, the Fn byte is no key",
		   "42 30 48 46 32 18 -30 -48 -46 -32 -18 -42 ");

	setup = detect(0x05AC, 0x0221, apple_usb_media_descriptor,
				   sizeof(apple_usb_media_descriptor));
	check("its second interface offers media keys and no typing",
		  setup.type == INPUT_KEYBOARD_MEDIA && !setup.layout.typing &&
			  setup.layout.count == 3);

	setup = detect(0x05AC, 0x021B, apple_usb_descriptor,
				   sizeof(apple_usb_descriptor));
	start_detected(&keyboard, &setup);
	const uint8_t laptop[] = {0x3C, 0x3D, 0x3E, 0x43};
	press_with_fn(&keyboard, laptop, sizeof(laptop), true);
	expect("an old Apple laptop has mute and volume on F3 to F5",
		   "mute V- V+ 68 -68 ");
	setup = detect(0x05AC, 0x023F, apple_usb_descriptor,
				   sizeof(apple_usb_descriptor));
	start_detected(&keyboard, &setup);
	const uint8_t air[] = {0x42, 0x43, 0x44, 0x45};
	press_with_fn(&keyboard, air, sizeof(air), true);
	expect("a MacBook Air of 2010 has mute and volume on F9 to F11",
		   "mute V- V+ 88 -88 ");

	check(
		"the MacBook keyboard works by Bluetooth ID and without an ID",
		detect(0x004C, 0x0267, macbook_descriptor, sizeof(macbook_descriptor))
					.type == INPUT_KEYBOARD_APPLE &&
			detect(0, 0, macbook_descriptor, sizeof(macbook_descriptor)).type ==
				INPUT_KEYBOARD_APPLE);

	setup = detect(0x046D, 0xC31C, apple_usb_descriptor,
				   sizeof(apple_usb_descriptor));
	start_detected(&keyboard, &setup);
	press_with_fn(&keyboard, keys, sizeof(keys), true);
	check("an Fn bit of another vendor is not trusted",
		  setup.type == INPUT_KEYBOARD_PLAIN);
	expect("its function keys and letters still type",
		   "59 -59 60 -60 68 -68 87 -87 88 -88 30 -30 ");

	setup = detect(0x05AC, 0x0221, standard_keyboard_descriptor,
				   sizeof(standard_keyboard_descriptor));
	check("an Apple ID without Fn key is a plain keyboard",
		  setup.type == INPUT_KEYBOARD_PLAIN &&
			  setup.protocol == INPUT_PROTOCOL_BOOT && setup.layout.typing);
	check("a keyboard without descriptor is a plain keyboard",
		  detect(0x05AC, 0x0221, NULL, 0).type == INPUT_KEYBOARD_PLAIN);

	bool typed = true;
	for (size_t length = 0; length <= sizeof(apple_usb_descriptor); length++) {
		typed &= typing_survives(apple_usb_descriptor, length);
	}
	check("typing works with a descriptor cut off anywhere", typed);

	uint32_t random = 1;
	for (int round = 0; round < 200000; round++) {
		uint8_t damaged[sizeof(macbook_descriptor)];
		const bool noise = round % 2 != 0;
		memcpy(damaged, macbook_descriptor, sizeof(damaged));
		for (size_t index = 0; index < (noise ? sizeof(damaged) : 3); index++) {
			random = random * 1664525U + 1013904223U;
			damaged[noise ? index : (random >> 8) % sizeof(damaged)] =
				(uint8_t)(random >> 24);
		}
		setup = detect(0x05AC, 0x0221, damaged, sizeof(damaged));
		start_detected(&keyboard, &setup);
		(void)input_keyboard_full_report(&keyboard, 1,
										 (const uint8_t[9]){0, 0, 4}, 9, 0);
		(void)input_keyboard_full_report(&keyboard, 1, (const uint8_t[2]){0}, 2,
										 0);
		log_text[0] = '\0';
	}
	check("200000 damaged descriptors are survived", true);
}

static void press_times(Levels* levels, InputMediaKey pressed, int times) {
	for (int press = 0; press < times; press++) {
		levels_press(levels, pressed);
	}
}

static void level_tests(void) {
	Levels levels = levels_start;
	press_times(&levels, INPUT_BRIGHTNESS_DOWN, 40);
	check("brightness stops at 1, never off", levels.brightness == 1);
	press_times(&levels, INPUT_BRIGHTNESS_UP, 40);
	check("brightness stops at 16", levels.brightness == LEVELS_MAX);
	levels_press(&levels, INPUT_MUTE);
	check("mute keeps the volume",
		  levels.muted && levels.volume == LEVELS_VOLUME_START);
	levels_press(&levels, INPUT_MUTE);
	check("unmute restores the volume",
		  !levels.muted && levels.volume == LEVELS_VOLUME_START);
	levels_press(&levels, INPUT_MUTE);
	levels_press(&levels, INPUT_VOLUME_DOWN);
	check("volume down while muted stays silent",
		  levels.muted && levels.volume == LEVELS_VOLUME_START - 1);
	levels_press(&levels, INPUT_VOLUME_UP);
	check("volume up while muted restores the volume",
		  !levels.muted && levels.volume == LEVELS_VOLUME_START - 1);
	press_times(&levels, INPUT_VOLUME_DOWN, LEVELS_VOLUME_START - 1);
	check("volume 0 is mute", levels.muted);
	levels_press(&levels, INPUT_VOLUME_UP);
	check("volume up from 0 gives 1", !levels.muted && levels.volume == 1);
	press_times(&levels, INPUT_VOLUME_UP, 40);
	check("volume stops at 16", levels.volume == LEVELS_MAX);
}

int main(void) {
	keyboard_tests();
	consumer_tests();
	apple_tests();
	detect_tests();
	level_tests();
	mouse_tests();
	printf(failures ? "input-test FAILED\n" : "input-test passed\n");
	return failures ? 1 : 0;
}
