#include "descriptor.h"

enum {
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
	SAVED_STATES = 4,
	LONG_ITEM = 0xFE,
	APPLICATION = 0x01,
};

typedef struct {
	DescriptorInput input;
	int depth;
	int saved_count;
	struct {
		uint16_t page;
		int32_t minimum;
		uint32_t size;
		uint32_t count;
		uint8_t report_id;
	} saved[SAVED_STATES];
	uint16_t offsets[256];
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

uint32_t descriptor_usage(const DescriptorInput* input, uint32_t index) {
	uint32_t usage = 0;
	if (input->range) {
		usage = input->usage_minimum + index;
		if (usage > input->usage_maximum) {
			return 0;
		}
	} else if (input->usage_count != 0) {
		const uint32_t last = input->usage_count - 1;
		const uint32_t at = index < last ? index : last;
		if (at >= DESCRIPTOR_USAGES) {
			return 0;
		}
		usage = input->usages[at];
	}
	return usage > 0xFFFF ? usage : ((uint32_t)input->page << 16) | usage;
}

static bool visit_input(Parser* parser, uint8_t flags, DescriptorVisit* visit,
						void* context) {
	DescriptorInput* input = &parser->input;
	uint16_t* offset = &parser->offsets[input->report_id];
	const uint64_t end = *offset + (uint64_t)input->size * input->count;
	if (end > 0xFFFF) {
		return false;
	}
	input->offset = *offset;
	input->flags = flags;
	*offset = (uint16_t)end;
	return visit(context, input);
}

static bool save_globals(Parser* parser) {
	if (parser->saved_count == SAVED_STATES) {
		return false;
	}
	const DescriptorInput* input = &parser->input;
	const int at = parser->saved_count++;
	parser->saved[at].page = input->page;
	parser->saved[at].minimum = input->minimum;
	parser->saved[at].size = input->size;
	parser->saved[at].count = input->count;
	parser->saved[at].report_id = input->report_id;
	return true;
}

static bool restore_globals(Parser* parser) {
	if (parser->saved_count == 0) {
		return false;
	}
	DescriptorInput* input = &parser->input;
	const int at = --parser->saved_count;
	input->page = parser->saved[at].page;
	input->minimum = parser->saved[at].minimum;
	input->size = parser->saved[at].size;
	input->count = parser->saved[at].count;
	input->report_id = parser->saved[at].report_id;
	return true;
}

bool descriptor_walk(const uint8_t* descriptor, size_t length,
					 DescriptorVisit* visit, void* context) {
	Parser parser = {0};
	DescriptorInput* input = &parser.input;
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
				input->page = (uint16_t)value;
				break;
			case GLOBAL_MINIMUM:
				input->minimum = signed_value(data, size);
				break;
			case GLOBAL_SIZE:
				input->size = value;
				break;
			case GLOBAL_COUNT:
				input->count = value;
				break;
			case GLOBAL_ID:
				if (value == 0 || value > 255) {
					return false;
				}
				input->report_id = (uint8_t)value;
				break;
			case GLOBAL_PUSH:
				if (!save_globals(&parser)) {
					return false;
				}
				break;
			case GLOBAL_POP:
				if (!restore_globals(&parser)) {
					return false;
				}
				break;
			case LOCAL_USAGE:
				if (input->usage_count < DESCRIPTOR_USAGES) {
					input->usages[input->usage_count] =
						size == 4 ? value
								  : ((uint32_t)input->page << 16) | value;
				}
				input->usage_count++;
				break;
			case LOCAL_MINIMUM:
				input->usage_minimum = value;
				input->range = true;
				break;
			case LOCAL_MAXIMUM:
				input->usage_maximum = value;
				input->range = true;
				break;
			case MAIN_COLLECTION:
				if (parser.depth == 0 && value == APPLICATION) {
					input->application = descriptor_usage(input, 0);
				}
				parser.depth++;
				break;
			case MAIN_END:
				if (parser.depth == 0) {
					return false;
				}
				parser.depth--;
				if (parser.depth == 0) {
					input->application = 0;
				}
				break;
			case MAIN_INPUT:
				if (!visit_input(&parser, (uint8_t)value, visit, context)) {
					return false;
				}
				break;
			default:
				break;
		}
		if ((prefix & 0x0C) == 0x00) {
			input->usage_count = 0;
			input->range = false;
			input->usage_minimum = 0;
			input->usage_maximum = 0;
		}
	}
	return true;
}
