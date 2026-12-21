#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PAGE_UNKNOWN = -1, PAGE_LIMIT = 32 };

typedef enum {
	BASIS_REFUSED,
	BASIS_STANDARD,
	BASIS_PAGE,
	BASIS_TABLE,
	BASIS_READ_BACK,
	BASIS_POWER,
	BASIS_LIGHT,
	BASIS_TOUCH,
	BASIS_SOURCE
} Basis;

typedef struct {
	int page;
	uint16_t seen[PAGE_LIMIT][256];
} PanelMemory;

typedef struct {
	const uint8_t* bytes;
	size_t size;
} SetupTable;

void memory_forget(PanelMemory* memory);
void memory_read(PanelMemory* memory, uint8_t reg, uint8_t value);
void memory_written(PanelMemory* memory, uint8_t reg, const uint8_t* data,
					size_t size);
Basis guard_dsi(const PanelMemory* memory, SetupTable table, uint8_t reg,
				const uint8_t* data, size_t size, bool sourced, char* why,
				size_t room);
Basis guard_i2c(uint8_t address, const uint8_t* data, size_t size, bool sourced,
				char* why, size_t room);
bool guard_host(uint32_t offset, uint32_t now, uint32_t wanted);
bool guard_phy(uint8_t reg, const uint8_t* value);
bool guard_hdmi_chip(uint8_t reg, uint8_t now, uint8_t wanted);
const char* basis_name(Basis basis);
