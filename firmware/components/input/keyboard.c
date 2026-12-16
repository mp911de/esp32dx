#include <string.h>

#include "input.h"

enum {
	FIRST_USAGE = 0x04,
	LAST_USAGE = 0x65,
	ERROR_USAGE_LAST = 0x03,
	KEYS_OFFSET = 2,
	BOOT_REPORT = KEYS_OFFSET + INPUT_BOOT_KEYS,
	KEY_PAUSE = 119,
	USAGE_MUTE = 0x7F,
};

static const uint8_t usage_codes[LAST_USAGE - FIRST_USAGE + 1] = {
	30,  48,  46,  32,  18,  33,  34,  35,  23,  36, 37, 38, 50,  49,
	24,  25,  16,  19,  31,  20,  22,  47,  17,  45, 21, 44, 2,   3,
	4,   5,   6,   7,   8,   9,   10,  11,  28,  1,  14, 15, 57,  12,
	13,  26,  27,  43,  43,  39,  40,  41,  51,  52, 53, 58, 59,  60,
	61,  62,  63,  64,  65,  66,  67,  68,  87,  88, 99, 70, 119, 110,
	102, 104, 111, 107, 109, 106, 105, 108, 103, 69, 98, 55, 74,  78,
	96,  79,  80,  81,  75,  76,  77,  71,  72,  73, 82, 83, 86,  127,
};

static const uint8_t modifier_codes[8] = {29, 42, 56, 125, 97, 54, 100, 126};

static int hid_usage_to_keycode(uint8_t usage) {
	if (usage < FIRST_USAGE || usage > LAST_USAGE) {
		return 0;
	}
	return usage_codes[usage - FIRST_USAGE];
}

static bool usage_to_media_key(const InputMediaLayout* layout, uint8_t usage,
							   bool fn, InputMediaKey* key) {
	const uint8_t mute = layout->mute_usage;
	const uint8_t usages[][2] = {{0x3A, INPUT_BRIGHTNESS_DOWN},
								 {0x3B, INPUT_BRIGHTNESS_UP},
								 {mute, INPUT_MUTE},
								 {(uint8_t)(mute + 1), INPUT_VOLUME_DOWN},
								 {(uint8_t)(mute + 2), INPUT_VOLUME_UP},
								 {USAGE_MUTE, INPUT_MUTE},
								 {0x80, INPUT_VOLUME_UP},
								 {0x81, INPUT_VOLUME_DOWN}};
	for (size_t index = 0; index < sizeof(usages) / sizeof(usages[0]);
		 index++) {
		if (usages[index][0] == usage && (fn || usage >= USAGE_MUTE)) {
			*key = (InputMediaKey)usages[index][1];
			return true;
		}
	}
	return false;
}

static bool press_media_usage(InputKeyboard* keyboard, uint8_t usage,
							  uint64_t now_us) {
	InputMediaKey key = INPUT_MEDIA_KEYS;
	uint8_t* slot = memchr(keyboard->media_usages, 0, INPUT_BOOT_KEYS);
	if (slot == NULL ||
		!usage_to_media_key(&keyboard->media.layout, usage,
							input_media_fn(&keyboard->media), &key)) {
		return false;
	}
	*slot = usage;
	input_media_hold(&keyboard->media, key, true, now_us);
	return true;
}

static bool release_media_usage(InputKeyboard* keyboard, uint8_t usage,
								uint64_t now_us) {
	InputMediaKey key = INPUT_MEDIA_KEYS;
	uint8_t* slot = memchr(keyboard->media_usages, usage, INPUT_BOOT_KEYS);
	if (slot == NULL ||
		!usage_to_media_key(&keyboard->media.layout, usage, true, &key)) {
		return false;
	}
	*slot = 0;
	input_media_hold(&keyboard->media, key, false, now_us);
	return true;
}

static bool report_contains_usage(const uint8_t* keys, uint8_t usage) {
	return memchr(keys, usage, INPUT_BOOT_KEYS) != NULL;
}

static void emit_key_event(InputKeyboard* keyboard, int code, bool down) {
	if (code != 0) {
		keyboard->sink.key(keyboard->sink.context, code, down);
	}
}

void input_keyboard_start(InputKeyboard* keyboard, InputSink sink) {
	*keyboard = (InputKeyboard){.sink = sink, .media.press = sink.media};
}

void input_keyboard_protocol(InputKeyboard* keyboard, InputProtocol protocol) {
	keyboard->protocol = protocol;
}

static void decode_boot_report(InputKeyboard* keyboard, const uint8_t* report,
							   uint64_t now_us) {
	const uint8_t modifiers = report[0];
	const uint8_t* keys = report + 2;
	for (int slot = 0; slot < INPUT_BOOT_KEYS; slot++) {
		if (keys[slot] != 0 && keys[slot] <= ERROR_USAGE_LAST) {
			return;
		}
	}
	for (int slot = 0; slot < INPUT_BOOT_KEYS; slot++) {
		const uint8_t usage = keyboard->keys[slot];
		if (usage != 0 && !report_contains_usage(keys, usage) &&
			!release_media_usage(keyboard, usage, now_us)) {
			const int code = hid_usage_to_keycode(usage);
			emit_key_event(keyboard, code, false);
			if (code == keyboard->repeat_code) {
				keyboard->repeat_code = 0;
			}
		}
	}
	for (int bit = 0; bit < 8; bit++) {
		if ((keyboard->modifiers & ~modifiers) & (1U << bit)) {
			emit_key_event(keyboard, modifier_codes[bit], false);
		}
	}
	for (int bit = 0; bit < 8; bit++) {
		if ((modifiers & ~keyboard->modifiers) & (1U << bit)) {
			emit_key_event(keyboard, modifier_codes[bit], true);
		}
	}
	for (int slot = 0; slot < INPUT_BOOT_KEYS; slot++) {
		const uint8_t usage = keys[slot];
		if (usage != 0 && !report_contains_usage(keyboard->keys, usage) &&
			!press_media_usage(keyboard, usage, now_us)) {
			const int code = hid_usage_to_keycode(usage);
			emit_key_event(keyboard, code, true);
			if (code != 0 && code != KEY_PAUSE) {
				keyboard->repeat_code = code;
				keyboard->repeat_at = now_us + INPUT_REPEAT_DELAY_US;
			}
		}
	}
	keyboard->modifiers = modifiers;
	memcpy(keyboard->keys, keys, INPUT_BOOT_KEYS);
}

bool input_keyboard_report(InputKeyboard* keyboard, const uint8_t* report,
						   size_t length, uint64_t now_us) {
	if (keyboard->protocol == INPUT_PROTOCOL_PENDING) {
		return true;
	}
	if (keyboard->protocol == INPUT_PROTOCOL_OTHER || length < BOOT_REPORT) {
		return false;
	}
	decode_boot_report(keyboard, report, now_us);
	return true;
}

void input_keyboard_layout(InputKeyboard* keyboard,
						   const InputMediaLayout* layout) {
	keyboard->protocol = INPUT_PROTOCOL_REPORT;
	input_media_start(&keyboard->media, keyboard->sink.media, layout);
}

bool input_keyboard_full_report(InputKeyboard* keyboard, uint8_t report_id,
								const uint8_t* report, size_t length,
								uint64_t now_us) {
	input_media_report(&keyboard->media, report_id, report, length, now_us);
	const InputMediaLayout* layout = &keyboard->media.layout;
	if (report_id != layout->typing_report) {
		return true;
	}
	const size_t typed = KEYS_OFFSET + layout->typing_keys;
	if (length < typed) {
		return false;
	}
	uint8_t boot[BOOT_REPORT] = {0};
	memcpy(boot, report, typed);
	return input_keyboard_report(keyboard, boot, sizeof(boot), now_us);
}

void input_keyboard_repeat(InputKeyboard* keyboard, uint64_t now_us) {
	input_media_repeat(&keyboard->media, now_us);
	if (keyboard->repeat_code == 0 || now_us < keyboard->repeat_at) {
		return;
	}
	emit_key_event(keyboard, keyboard->repeat_code, true);
	keyboard->repeat_at += INPUT_REPEAT_PERIOD_US;
	if (keyboard->repeat_at <= now_us) {
		keyboard->repeat_at = now_us + INPUT_REPEAT_PERIOD_US;
	}
}

void input_keyboard_release(InputKeyboard* keyboard) {
	static const uint8_t none[BOOT_REPORT] = {0};
	decode_boot_report(keyboard, none, 0);
	input_media_release(&keyboard->media);
}

uint8_t input_keyboard_leds(unsigned ps2_leds) {
	return (uint8_t)(((ps2_leds & 6U) >> 1) | ((ps2_leds & 1U) << 2));
}
