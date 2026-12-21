#include "descriptor.h"
#include "input.h"

enum {
	PAGE_KEYBOARD = 0x07,
	PAGE_CONSUMER = 0x0C,
	APPLICATION_KEYBOARD = 0x00010006,
	FIRST_MODIFIER = 0xE0,
	MODIFIERS = 8,
	KEYS_OFFSET = 16,
	FIELD_BITS_MAX = 16,
	KEY_FN = INPUT_MEDIA_KEYS,
	ANY_VALUE = 0,
	USAGE_F3 = 0x3C,
	USAGE_F9 = 0x42,
	USAGE_F10 = 0x43,
	VENDOR_UNKNOWN = 0,
	VENDOR_APPLE_USB = 0x05AC,
	VENDOR_APPLE_BLUETOOTH = 0x004C,
};

static const uint16_t consumer_usages[INPUT_MEDIA_KEYS] = {
	[INPUT_BRIGHTNESS_UP] = 0x6F, [INPUT_BRIGHTNESS_DOWN] = 0x70,
	[INPUT_VOLUME_UP] = 0xE9,     [INPUT_VOLUME_DOWN] = 0xEA,
	[INPUT_MUTE] = 0xE2,          [INPUT_EJECT] = 0xB8,
};

typedef struct {
	InputMediaLayout layout;
	uint16_t modifier_reports[256 / 16];
} Search;

static int media_key(const DescriptorInput* input, uint32_t usage) {
	const bool variable = (input->flags & DESCRIPTOR_VARIABLE) != 0;
	if (usage >> 16 == PAGE_CONSUMER && (!variable || input->size == 1)) {
		for (int key = 0; key < INPUT_MEDIA_KEYS; key++) {
			if (consumer_usages[key] == (uint16_t)usage) {
				return key;
			}
		}
	}
	const bool fn =
		usage == 0x00FF0003 || usage == 0xFF000003 || usage == 0xFF010003;
	const bool keyboard = input->application == APPLICATION_KEYBOARD;
	return fn && variable && keyboard ? KEY_FN : -1;
}

static void add_match(InputMediaLayout* layout, const DescriptorInput* input,
					  uint32_t slot, int64_t value, int key) {
	if (layout->count < INPUT_MEDIA_MATCHES && value <= 0xFFFF) {
		layout->matches[layout->count++] = (InputMediaMatch){
			.offset = (uint16_t)(input->offset + slot * input->size),
			.value = (uint16_t)value,
			.size = (uint8_t)input->size,
			.report_id = input->report_id,
			.key = (uint8_t)key};
	}
}

static void find_typing(Search* search, const DescriptorInput* input) {
	InputMediaLayout* layout = &search->layout;
	uint16_t* reports = &search->modifier_reports[input->report_id / 16];
	const uint16_t report = (uint16_t)(1U << (input->report_id % 16));
	const uint32_t first = descriptor_usage(input, 0);
	if (layout->typing || input->application != APPLICATION_KEYBOARD ||
		first >> 16 != PAGE_KEYBOARD) {
		return;
	}
	if ((input->flags & DESCRIPTOR_VARIABLE) && input->offset == 0 &&
		input->size == 1 && input->count == MODIFIERS &&
		(uint16_t)first == FIRST_MODIFIER) {
		*reports |= report;
	} else if (!(input->flags & DESCRIPTOR_VARIABLE) && (*reports & report) &&
			   input->offset == KEYS_OFFSET && input->size == 8 &&
			   input->count > 0 && (uint16_t)first == 0 &&
			   input->minimum == 0) {
		layout->typing = true;
		layout->typing_report = input->report_id;
		layout->typing_keys = input->count < INPUT_BOOT_KEYS
								  ? (uint8_t)input->count
								  : INPUT_BOOT_KEYS;
	}
}

static bool visit_media_input(void* context, const DescriptorInput* input) {
	Search* search = context;
	InputMediaLayout* layout = &search->layout;
	layout->numbered |= input->report_id != 0;
	if ((input->flags & DESCRIPTOR_CONSTANT) || input->size == 0 ||
		input->size > FIELD_BITS_MAX) {
		return true;
	}
	find_typing(search, input);
	if (input->flags & DESCRIPTOR_VARIABLE) {
		for (uint32_t slot = 0; slot < input->count; slot++) {
			const int key = media_key(input, descriptor_usage(input, slot));
			if (key >= 0) {
				add_match(layout, input, slot, ANY_VALUE, key);
			}
		}
		return true;
	}
	const uint32_t usages =
		input->range ? input->usage_maximum - input->usage_minimum + 1
					 : input->usage_count;
	for (uint32_t index = 0; index < usages && index <= 0xFFFF; index++) {
		const int key = media_key(input, descriptor_usage(input, index));
		const int64_t value = (int64_t)input->minimum + index;
		if (key < 0 || value <= ANY_VALUE) {
			continue;
		}
		for (uint32_t slot = 0; slot < input->count; slot++) {
			add_match(layout, input, slot, value, key);
		}
	}
	return true;
}

static bool read_layout(InputMediaLayout* layout, const uint8_t* descriptor,
						size_t length) {
	Search search = {.layout.mute_usage = USAGE_F10};
	if (!descriptor_walk(descriptor, length, visit_media_input, &search)) {
		return false;
	}
	*layout = search.layout;
	return true;
}

bool input_media_layout(InputMediaLayout* layout, const uint8_t* descriptor,
						size_t length) {
	InputMediaLayout found;
	if (!read_layout(&found, descriptor, length) || found.count == 0) {
		return false;
	}
	*layout = found;
	return true;
}

static bool has_fn(const InputMediaLayout* layout) {
	for (unsigned index = 0; index < layout->count; index++) {
		if (layout->matches[index].key == KEY_FN) {
			return true;
		}
	}
	return false;
}

static void remove_fn(InputMediaLayout* layout) {
	uint8_t kept = 0;
	for (unsigned index = 0; index < layout->count; index++) {
		if (layout->matches[index].key != KEY_FN) {
			layout->matches[kept++] = layout->matches[index];
		}
	}
	layout->count = kept;
}

static uint8_t apple_mute_usage(uint16_t product) {
	if (product >= 0x020E && product <= 0x021C) {
		return USAGE_F3;
	}
	return product >= 0x023F && product <= 0x0244 ? USAGE_F9 : USAGE_F10;
}

void input_keyboard_detect(InputKeyboardSetup* setup,
						   const InputDevice* device) {
	InputMediaLayout* layout = &setup->layout;
	*setup = (InputKeyboardSetup){.type = INPUT_KEYBOARD_PLAIN,
								  .protocol = INPUT_PROTOCOL_BOOT,
								  .reason = "no readable descriptor"};
	if (device->descriptor == NULL || device->length == 0 ||
		!read_layout(layout, device->descriptor, device->length)) {
		return;
	}
	const bool apple = device->vendor == VENDOR_APPLE_USB ||
					   device->vendor == VENDOR_APPLE_BLUETOOTH;
	if (has_fn(layout) && layout->typing &&
		(apple || device->vendor == VENDOR_UNKNOWN)) {
		setup->type = INPUT_KEYBOARD_APPLE;
		setup->reason = apple ? "Apple ID and Fn key" : "Fn key, no vendor ID";
		if (apple) {
			layout->mute_usage = apple_mute_usage(device->product);
		}
	} else {
		remove_fn(layout);
		if (layout->count == 0) {
			setup->reason = "no media keys in the descriptor";
			return;
		}
		setup->type = INPUT_KEYBOARD_MEDIA;
		setup->reason = "media keys in the descriptor";
	}
	if (layout->typing) {
		setup->protocol = INPUT_PROTOCOL_REPORT;
	}
}

const char* input_keyboard_type_name(InputKeyboardType type) {
	static const char* const names[] = {
		[INPUT_KEYBOARD_PLAIN] = "typing only",
		[INPUT_KEYBOARD_APPLE] = "Apple Fn keys",
		[INPUT_KEYBOARD_MEDIA] = "media keys"};
	return names[type];
}

void input_media_start(InputMedia* media, InputMediaPress* press,
					   const InputMediaLayout* layout) {
	*media = (InputMedia){.press = press, .layout = *layout};
}

static bool matches(const InputMediaMatch* match, const uint8_t* report,
					size_t length) {
	uint32_t value = 0;
	if ((size_t)(match->offset + match->size + 7) / 8 > length) {
		return false;
	}
	for (unsigned bit = 0; bit < match->size; bit++) {
		const unsigned at = match->offset + bit;
		value |= (uint32_t)((report[at / 8] >> (at % 8)) & 1U) << bit;
	}
	return match->value == ANY_VALUE ? value != 0 : value == match->value;
}

static void emit_media_key(const InputMedia* media, InputMediaKey key) {
	if (media->press != NULL) {
		media->press(key);
	}
}

void input_media_hold(InputMedia* media, InputMediaKey key, bool down,
					  uint64_t now_us) {
	const unsigned bit = 1U << key;
	const bool held = (media->held & bit) != 0;
	if (held == down) {
		return;
	}
	media->held ^= bit;
	if (down) {
		emit_media_key(media, key);
		media->repeat = key;
		media->repeat_at = now_us + INPUT_REPEAT_DELAY_US;
	}
}

bool input_media_fn(const InputMedia* media) {
	return (media->held & (1U << KEY_FN)) != 0;
}

void input_media_report(InputMedia* media, uint8_t report_id,
						const uint8_t* report, size_t length, uint64_t now_us) {
	const InputMediaLayout* layout = &media->layout;
	unsigned known = 0;
	unsigned down = 0;
	for (unsigned index = 0; index < layout->count; index++) {
		const InputMediaMatch* match = &layout->matches[index];
		if (match->report_id == report_id) {
			known |= 1U << match->key;
			if (matches(match, report, length)) {
				down |= 1U << match->key;
			}
		}
	}
	for (int key = 0; key < INPUT_MEDIA_KEYS; key++) {
		if (known & (1U << key)) {
			input_media_hold(media, (InputMediaKey)key,
							 (down & (1U << key)) != 0, now_us);
		}
	}
	if (known & (1U << KEY_FN)) {
		media->held = (media->held & ~(1U << KEY_FN)) | (down & (1U << KEY_FN));
	}
}

void input_media_repeat(InputMedia* media, uint64_t now_us) {
	if (media->repeat == INPUT_MUTE || media->repeat == INPUT_EJECT ||
		!(media->held & (1U << media->repeat)) || now_us < media->repeat_at) {
		return;
	}
	emit_media_key(media, media->repeat);
	media->repeat_at += INPUT_REPEAT_PERIOD_US;
	if (media->repeat_at <= now_us) {
		media->repeat_at = now_us + INPUT_REPEAT_PERIOD_US;
	}
}

void input_media_release(InputMedia* media) { media->held = 0; }
