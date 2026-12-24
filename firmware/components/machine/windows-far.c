#include "windows-internal.h"

enum { FRAME_ARGUMENTS = 12 };

static uint8_t* host(Call* call, Far far, bool write, uint32_t* room) {
	uint8_t* bytes = NULL;
	if (call->status != STATUS_DONE) {
		return NULL;
	}
	switch (
		cpui386_far(call->cpu, far.selector, far.offset, write, &bytes, room)) {
		case CPUI386_FAR_OK:
			return bytes;
		case CPUI386_FAR_TOUCH:
			call->status = write ? STATUS_TOUCH_WRITE : STATUS_TOUCH_READ;
			call->touch = far;
			return NULL;
		default:
			call->status = STATUS_LOST;
			return NULL;
	}
}

bool windows_far_probe(Call* call, Far far, uint32_t size, bool write) {
	while (size > 0) {
		uint32_t room = 0;
		if (host(call, far, write, &room) == NULL) {
			return false;
		}
		const uint32_t step = room < size ? room : size;
		far.offset += step;
		size -= step;
	}
	return true;
}

bool windows_far_read(Call* call, Far far, void* to, uint32_t size) {
	uint8_t* target = to;
	while (size > 0) {
		uint32_t room = 0;
		const uint8_t* bytes = host(call, far, false, &room);
		if (bytes == NULL) {
			memset(target, 0, size);
			return false;
		}
		const uint32_t step = room < size ? room : size;
		memcpy(target, bytes, step);
		target += step;
		far.offset += step;
		size -= step;
	}
	return true;
}

bool windows_far_write(Call* call, Far far, const void* from, uint32_t size) {
	const uint8_t* source = from;
	while (size > 0) {
		uint32_t room = 0;
		uint8_t* bytes = host(call, far, true, &room);
		if (bytes == NULL) {
			return false;
		}
		const uint32_t step = room < size ? room : size;
		memcpy(bytes, source, step);
		source += step;
		far.offset += step;
		size -= step;
	}
	return true;
}

uint32_t windows_arg_dword(Call* call, unsigned int at) {
	uint8_t bytes[4];
	windows_far_read(call, far_add(call->frame, FRAME_ARGUMENTS + at), bytes,
					 sizeof(bytes));
	return get_dword(bytes);
}

Far windows_arg_far(Call* call, unsigned int at) {
	const uint32_t value = windows_arg_dword(call, at);
	return (Far){.selector = (uint16_t)(value >> 16), .offset = value & 0xFFFF};
}

uint16_t windows_arg_word(Call* call, unsigned int at) {
	uint8_t bytes[2];
	windows_far_read(call, far_add(call->frame, FRAME_ARGUMENTS + at), bytes,
					 sizeof(bytes));
	return get_word(bytes);
}

int windows_arg_int(Call* call, unsigned int at) {
	return (int16_t)windows_arg_word(call, at);
}
