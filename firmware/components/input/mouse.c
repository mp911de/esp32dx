#include "input.h"

enum {
	PAGE_DESKTOP = 0x01,
	PAGE_BUTTON = 0x09,
	USAGE_MOUSE = 0x02,
	USAGE_X = 0x30,
	USAGE_Y = 0x31,
	USAGE_WHEEL = 0x38,
	USAGES = 16,
	FIELD_BITS_MAX = 16,
	MAIN_INPUT = 0x80,
	MAIN_COLLECTION = 0xA0,
	MAIN_END = 0xC0,
	GLOBAL_PAGE = 0x04,
	GLOBAL_MINIMUM = 0x14,
	GLOBAL_SIZE = 0x74,
	GLOBAL_ID = 0x84,
	GLOBAL_COUNT = 0x94,
	GLOBAL_PUSH = 0xA4,
	GLOBAL_POP = 0xB4,
	LOCAL_USAGE = 0x08,
	LOCAL_MINIMUM = 0x18,
	LOCAL_MAXIMUM = 0x28,
	LONG_ITEM = 0xFE,
	INPUT_CONSTANT = 0x01,
	INPUT_VARIABLE = 0x02,
	INPUT_RELATIVE = 0x04,
	APPLICATION = 0x01,
};

const InputMouseLayout input_boot_mouse = {
	.button_count = INPUT_MOUSE_BUTTONS,
	.buttons = {0, 1, 2},
	.x = {.offset = 8, .size = 8, .is_signed = true},
	.y = {.offset = 16, .size = 8, .is_signed = true},
	.bits = 24,
};

typedef struct {
	uint16_t page;
	int32_t minimum;
	uint32_t size;
	uint32_t count;
	uint8_t id;
	uint32_t usages[USAGES];
	uint32_t usage_count;
	uint32_t usage_minimum;
	uint32_t usage_maximum;
	bool range;
	int depth;
	bool in_mouse;
	uint32_t offsets[256];
} Parser;

static uint32_t unsigned_value(const uint8_t* data, int size) {
	uint32_t value = 0;
	for (int index = 0; index < size; index++) {
		value |= (uint32_t)data[index] << (8 * index);
	}
	return value;
}

static int32_t signed_value(const uint8_t* data, int size) {
	const uint32_t value = unsigned_value(data, size);
	if (size == 0 || size == 4) {
		return (int32_t)value;
	}
	const uint32_t sign = 1U << (8 * size - 1);
	return (int32_t)((value ^ sign) - sign);
}

static uint32_t usage_at(const Parser* parser, uint32_t index) {
	uint32_t usage = 0;
	if (parser->range) {
		usage = parser->usage_minimum + index;
		if (usage > parser->usage_maximum) {
			return 0;
		}
	} else if (parser->usage_count != 0) {
		usage =
			parser
				->usages[index < parser->usage_count ? index
													 : parser->usage_count - 1];
	}
	return usage > 0xFFFF ? usage : ((uint32_t)parser->page << 16) | usage;
}

static bool map_mouse_field(InputMouseLayout* layout, const Parser* parser,
							uint32_t usage, uint32_t offset, uint8_t flags) {
	const uint16_t page = (uint16_t)(usage >> 16);
	const uint16_t id = (uint16_t)usage;
	InputField field = {.offset = (uint16_t)offset,
						.size = (uint8_t)parser->size,
						.is_signed = parser->minimum < 0};
	InputField* target = NULL;
	if (page == PAGE_BUTTON && id >= 1 && id <= INPUT_MOUSE_BUTTONS &&
		parser->size == 1) {
		layout->buttons[id - 1] = (uint16_t)offset;
		if (id > layout->button_count) {
			layout->button_count = (uint8_t)id;
		}
		return true;
	}
	if (page != PAGE_DESKTOP) {
		return true;
	}
	if (id == USAGE_X) {
		target = &layout->x;
	} else if (id == USAGE_Y) {
		target = &layout->y;
	} else if (id == USAGE_WHEEL) {
		target = &layout->wheel;
	} else {
		return true;
	}
	if (!(flags & INPUT_RELATIVE) || parser->size < 2 ||
		parser->size > FIELD_BITS_MAX) {
		return false;
	}
	*target = field;
	return true;
}

static bool parse_input_item(InputMouseLayout* layout, Parser* parser,
							 uint8_t flags) {
	uint32_t* offset = &parser->offsets[parser->id];
	const bool wanted =
		parser->in_mouse && !(flags & INPUT_CONSTANT) &&
		(flags & INPUT_VARIABLE) &&
		(layout->x.size == 0 || layout->report_id == parser->id);
	if (wanted) {
		for (uint32_t index = 0; index < parser->count; index++) {
			const uint32_t before = layout->x.size;
			if (!map_mouse_field(layout, parser, usage_at(parser, index),
								 *offset + index * parser->size, flags)) {
				return false;
			}
			if (before == 0 && layout->x.size != 0) {
				layout->report_id = parser->id;
			}
		}
	}
	*offset += parser->size * parser->count;
	return *offset <= 0xFFFF;
}

bool input_mouse_layout(InputMouseLayout* layout, const uint8_t* descriptor,
						size_t length) {
	Parser parser = {0};
	InputMouseLayout found = {0};
	size_t position = 0;
	while (position < length) {
		const uint8_t prefix = descriptor[position];
		if (prefix == LONG_ITEM) {
			return false;
		}
		const int size = (prefix & 3) == 3 ? 4 : prefix & 3;
		if (position + 1 + (size_t)size > length) {
			return false;
		}
		const uint8_t* data = descriptor + position + 1;
		const uint32_t value = unsigned_value(data, size);
		position += 1 + (size_t)size;
		switch (prefix & 0xFC) {
			case GLOBAL_PAGE:
				parser.page = (uint16_t)value;
				break;
			case GLOBAL_MINIMUM:
				parser.minimum = signed_value(data, size);
				break;
			case GLOBAL_SIZE:
				parser.size = value;
				break;
			case GLOBAL_COUNT:
				parser.count = value;
				break;
			case GLOBAL_ID:
				if (value == 0 || value > 255) {
					return false;
				}
				parser.id = (uint8_t)value;
				break;
			case GLOBAL_PUSH:
			case GLOBAL_POP:
				return false;
			case LOCAL_USAGE:
				if (parser.usage_count < USAGES) {
					parser.usages[parser.usage_count++] =
						size == 4 ? value
								  : ((uint32_t)parser.page << 16) | value;
				}
				break;
			case LOCAL_MINIMUM:
				parser.usage_minimum = value;
				parser.range = true;
				break;
			case LOCAL_MAXIMUM:
				parser.usage_maximum = value;
				parser.range = true;
				break;
			case MAIN_COLLECTION:
				if (parser.depth == 0 && value == APPLICATION) {
					parser.in_mouse =
						usage_at(&parser, 0) ==
						(((uint32_t)PAGE_DESKTOP << 16) | USAGE_MOUSE);
				}
				parser.depth++;
				break;
			case MAIN_END:
				if (parser.depth == 0) {
					return false;
				}
				parser.depth--;
				if (parser.depth == 0) {
					parser.in_mouse = false;
				}
				break;
			case MAIN_INPUT:
				if (!parse_input_item(&found, &parser, (uint8_t)value)) {
					return false;
				}
				break;
			default:
				break;
		}
		if ((prefix & 0x0C) == 0x00) {
			parser.usage_count = 0;
			parser.range = false;
			parser.usage_minimum = 0;
			parser.usage_maximum = 0;
		}
	}
	if (found.x.size == 0 || found.y.size == 0 || found.button_count == 0) {
		return false;
	}
	found.bits = (uint16_t)parser.offsets[found.report_id];
	*layout = found;
	return true;
}

static int field_value(const uint8_t* data, size_t length, InputField field) {
	if (field.size == 0 ||
		(size_t)(field.offset + field.size + 7) / 8 > length) {
		return 0;
	}
	uint32_t value = 0;
	for (unsigned bit = 0; bit < field.size; bit++) {
		const unsigned at = field.offset + bit;
		value |= (uint32_t)((data[at / 8] >> (at % 8)) & 1U) << bit;
	}
	if (field.is_signed && (value & (1U << (field.size - 1)))) {
		return (int)value - (int)(1U << field.size);
	}
	return (int)value;
}

static void emit_mouse_event(InputMouse* mouse, uint64_t now_us) {
	mouse->sink.mouse(mouse->sink.context, mouse->dx, mouse->dy, mouse->wheel,
					  mouse->buttons);
	mouse->dx = 0;
	mouse->dy = 0;
	mouse->wheel = 0;
	mouse->moved = false;
	mouse->sent_at = now_us;
}

void input_mouse_start(InputMouse* mouse, InputSink sink,
					   const InputMouseLayout* layout) {
	*mouse = (InputMouse){.sink = sink, .layout = *layout};
}

void input_mouse_report(InputMouse* mouse, const uint8_t* report, size_t length,
						uint64_t now_us) {
	const InputMouseLayout* layout = &mouse->layout;
	if (layout->report_id != 0) {
		if (length == 0 || report[0] != layout->report_id) {
			return;
		}
		report++;
		length--;
	}
	if (length * 8 < layout->bits) {
		return;
	}
	unsigned buttons = 0;
	for (unsigned index = 0; index < layout->button_count; index++) {
		const InputField button = {.offset = layout->buttons[index], .size = 1};
		buttons |= (unsigned)field_value(report, length, button) << index;
	}
	const int dx = field_value(report, length, layout->x);
	const int dy = field_value(report, length, layout->y);
	const int wheel = -field_value(report, length, layout->wheel);
	mouse->dx += dx;
	mouse->dy += dy;
	mouse->wheel += wheel;
	mouse->moved |= dx != 0 || dy != 0 || wheel != 0;
	if (buttons != mouse->buttons) {
		mouse->buttons = buttons;
		emit_mouse_event(mouse, now_us);
	} else {
		input_mouse_poll(mouse, now_us);
	}
}

void input_mouse_poll(InputMouse* mouse, uint64_t now_us) {
	if (mouse->moved && now_us - mouse->sent_at >= INPUT_MOUSE_PERIOD_US) {
		emit_mouse_event(mouse, now_us);
	}
}

void input_mouse_release(InputMouse* mouse) {
	if (mouse->buttons != 0 || mouse->moved) {
		mouse->buttons = 0;
		emit_mouse_event(mouse, mouse->sent_at);
	}
}
