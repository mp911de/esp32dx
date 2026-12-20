#include "guard.h"

#include <stdio.h>
#include <string.h>

enum {
	SEEN = 0x100,
	PAGE_SELECT = 0xff,
	SOFT_RESET = 0x01,
	MCU = 0x45,
	MCU_POWER = 2,
	MCU_LIGHT = 3,
	LIGHT_ON = 0x80,
	LIGHT_MAX = 31,
	TOUCH_MASTER = 0x41,
	TOUCH_SLAVE = 0x4f
};

typedef struct {
	uint8_t reg;
	uint8_t min;
	uint8_t max;
} Standard;

static const Standard standards[] = {
	{0x00, 0, 0}, {0x01, 0, 0}, {0x10, 0, 0}, {0x11, 0, 1}, {0x13, 0, 0},
	{0x20, 0, 0}, {0x21, 0, 0}, {0x22, 0, 0}, {0x23, 0, 0}, {0x28, 0, 0},
	{0x29, 0, 0}, {0x34, 0, 0}, {0x35, 1, 1}, {0x36, 1, 1}, {0x38, 0, 0},
	{0x39, 0, 0}, {0x3a, 1, 1}, {0x44, 2, 2}, {0x51, 1, 2}, {0x53, 1, 1},
	{0x55, 1, 1}};

typedef struct {
	uint8_t size;
	uint8_t bytes[8];
} Message;

static const Message touch_messages[] = {
	{2, {0xf6, 0x22}},
	{1, {0x22}},
	{1, {0x2f}},
	{3, {0xf2, 0x00, 0x03}},
	{2, {0x10, 0x10}},
	{4, {0x25, 0x62, 0x10, 0x18}},
	{5, {0x25, 0x00, 0x10, 0x04, 0x01}},
	{5, {0x25, 0x03, 0x10, 0x04, 0x00}},
	{8, {0x25, 0x24, 0x10, 0x05, 0xa5, 0xa5, 0xa5, 0xa5}},
	{4, {0x25, 0x24, 0x10, 0x05}},
	{4, {0x25, 0x9c, 0x00, 0x04}},
	{4, {0x25, 0x98, 0x00, 0x04}},
	{4, {0x25, 0xa0, 0x00, 0x04}},
	{4, {0x25, 0xa4, 0x00, 0x04}}};

void memory_forget(PanelMemory* memory) {
	memset(memory, 0, sizeof(*memory));
	memory->page = PAGE_UNKNOWN;
}

void memory_read(PanelMemory* memory, uint8_t reg, uint8_t value) {
	if (memory->page >= 0 && memory->page < PAGE_LIMIT) {
		memory->seen[memory->page][reg] = (uint16_t)(SEEN | value);
	}
}

static bool page_select(uint8_t reg, const uint8_t* data, size_t size) {
	return reg == PAGE_SELECT && size == 3 && data[0] == 0x5a && data[1] == 0xa5;
}

void memory_written(PanelMemory* memory, uint8_t reg, const uint8_t* data,
					size_t size) {
	if (page_select(reg, data, size)) {
		memory->page = data[2] < PAGE_LIMIT ? data[2] : PAGE_UNKNOWN;
	} else if (reg == PAGE_SELECT || (reg == SOFT_RESET && memory->page == 0)) {
		memory->page = PAGE_UNKNOWN;
	}
}

static bool in_table(SetupTable table, int page, uint8_t reg,
					 const uint8_t* data, size_t size) {
	int at_page = PAGE_UNKNOWN;
	for (size_t at = 0; at < table.size; at += 1U + table.bytes[at]) {
		const uint8_t* const entry = table.bytes + at + 1;
		const size_t params = table.bytes[at] - 1U;
		if (page_select(entry[0], entry + 1, params)) {
			at_page = entry[3];
			if (reg == PAGE_SELECT && params == size &&
				memcmp(entry + 1, data, size) == 0) {
				return true;
			}
		} else if (at_page == page && entry[0] == reg && params == size &&
				   memcmp(entry + 1, data, size) == 0) {
			return true;
		}
	}
	return false;
}

static bool standard(uint8_t reg, size_t size) {
	for (size_t i = 0; i < sizeof(standards) / sizeof(standards[0]); i++) {
		if (standards[i].reg == reg) {
			return size >= standards[i].min && size <= standards[i].max;
		}
	}
	return false;
}

static Basis by_source(bool sourced, char* why, size_t room, const char* text) {
	if (!sourced) {
		(void)snprintf(why, room, "%s", text);
	}
	return sourced ? BASIS_SOURCE : BASIS_REFUSED;
}

Basis guard_dsi(const PanelMemory* memory, SetupTable table, uint8_t reg,
				const uint8_t* data, size_t size, bool sourced, char* why,
				size_t room) {
	if (page_select(reg, data, size)) {
		return in_table(table, PAGE_UNKNOWN, reg, data, size)
				   ? BASIS_PAGE
				   : by_source(sourced, why, room,
							   "page not in the Raspberry Pi table, needs src=");
	}
	if (memory->page == PAGE_UNKNOWN) {
		(void)snprintf(why, room, "panel page unknown, select one first");
		return BASIS_REFUSED;
	}
	if (memory->page == 0 && standard(reg, size)) {
		return BASIS_STANDARD;
	}
	if (in_table(table, memory->page, reg, data, size)) {
		return BASIS_TABLE;
	}
	if (size == 1 && memory->seen[memory->page][reg] == (SEEN | data[0])) {
		return BASIS_READ_BACK;
	}
	return by_source(sourced, why, room,
					 "not a standard command, table value or value read "
					 "back, needs src=");
}

static Basis guard_mcu(const uint8_t* data, size_t size, char* why,
					   size_t room) {
	if (size == 2 && data[0] == MCU_POWER &&
		(data[1] == 0 || data[1] == 1 || data[1] == 3)) {
		return BASIS_POWER;
	}
	if (size == 2 && data[0] == MCU_LIGHT &&
		(data[1] == 0 ||
		 (data[1] >= LIGHT_ON && data[1] <= LIGHT_ON + LIGHT_MAX))) {
		return BASIS_LIGHT;
	}
	(void)snprintf(why, room,
				   "0x45 takes register 2 with 00 01 03 or register 3 with 00 "
				   "or 80..9f");
	return BASIS_REFUSED;
}

Basis guard_i2c(uint8_t address, const uint8_t* data, size_t size, bool sourced,
				char* why, size_t room) {
	if (address == MCU) {
		return guard_mcu(data, size, why, room);
	}
	if (address != TOUCH_MASTER && address != TOUCH_SLAVE) {
		(void)snprintf(why, room, "only 0x45, 0x41 and 0x4f take writes");
		return BASIS_REFUSED;
	}
	for (size_t i = 0; i < sizeof(touch_messages) / sizeof(touch_messages[0]);
		 i++) {
		if (touch_messages[i].size == size &&
			memcmp(touch_messages[i].bytes, data, size) == 0) {
			return BASIS_TOUCH;
		}
	}
	return by_source(sourced, why, room,
					 "not a message of the Raspberry Pi touch driver, needs "
					 "src=");
}

const char* basis_name(Basis basis) {
	static const char* const names[] = {
		[BASIS_REFUSED] = "refused",	 [BASIS_STANDARD] = "standard",
		[BASIS_PAGE] = "page",			 [BASIS_TABLE] = "table",
		[BASIS_READ_BACK] = "read-back", [BASIS_POWER] = "power",
		[BASIS_LIGHT] = "light",		 [BASIS_TOUCH] = "touch",
		[BASIS_SOURCE] = "source"};
	return names[basis];
}
