#include "descriptor.h"
#include "input.h"

enum {
	PAGE_DESKTOP = 0x01,
	PAGE_BUTTON = 0x09,
	USAGE_X = 0x30,
	USAGE_Y = 0x31,
	USAGE_WHEEL = 0x38,
	APPLICATION_MOUSE = 0x00010002,
	FIELD_BITS_MAX = 16,
};

const InputMouseLayout input_boot_mouse = {
	.button_count = INPUT_MOUSE_BUTTONS,
	.buttons = {0, 1, 2},
	.x = {.offset = 8, .size = 8, .is_signed = true},
	.y = {.offset = 16, .size = 8, .is_signed = true},
	.bits = 24,
};

static bool map_mouse_field(InputMouseLayout* layout,
							const DescriptorInput* input, uint32_t index) {
	const uint32_t usage = descriptor_usage(input, index);
	const uint32_t offset = input->offset + index * input->size;
	const uint16_t page = (uint16_t)(usage >> 16);
	const uint16_t id = (uint16_t)usage;
	InputField field = {.offset = (uint16_t)offset,
						.size = (uint8_t)input->size,
						.is_signed = input->minimum < 0};
	InputField* target = NULL;
	if (page == PAGE_BUTTON && id >= 1 && id <= INPUT_MOUSE_BUTTONS &&
		input->size == 1) {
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
	if (!(input->flags & DESCRIPTOR_RELATIVE) || input->size < 2 ||
		input->size > FIELD_BITS_MAX) {
		return false;
	}
	*target = field;
	return true;
}

static bool visit_mouse_input(void* context, const DescriptorInput* input) {
	InputMouseLayout* layout = context;
	const bool wanted =
		input->application == APPLICATION_MOUSE &&
		!(input->flags & DESCRIPTOR_CONSTANT) &&
		(input->flags & DESCRIPTOR_VARIABLE) &&
		(layout->x.size == 0 || layout->report_id == input->report_id);
	if (wanted) {
		for (uint32_t index = 0; index < input->count; index++) {
			const uint32_t before = layout->x.size;
			if (!map_mouse_field(layout, input, index)) {
				return false;
			}
			if (before == 0 && layout->x.size != 0) {
				layout->report_id = input->report_id;
			}
		}
	}
	if (layout->x.size != 0 && layout->report_id == input->report_id) {
		layout->bits = (uint16_t)(input->offset + input->size * input->count);
	}
	return true;
}

bool input_mouse_layout(InputMouseLayout* layout, const uint8_t* descriptor,
						size_t length) {
	InputMouseLayout found = {0};
	if (!descriptor_walk(descriptor, length, visit_mouse_input, &found) ||
		found.x.size == 0 || found.y.size == 0 || found.button_count == 0) {
		return false;
	}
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
