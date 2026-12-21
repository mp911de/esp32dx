#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { OPTICAL_BUFFER = 32768, OPTICAL_TIMEOUT_MS = 30000 };

typedef enum {
	OPTICAL_OK,
	OPTICAL_CHECK,
	OPTICAL_BROKEN,
	OPTICAL_GONE
} OpticalResult;

extern uint8_t optical_buffer[OPTICAL_BUFFER];

OpticalResult optical_command(const uint8_t* command, uint8_t length,
							  uint32_t size);
uint32_t optical_received(void);
bool optical_connected(void);
void optical_run(uint8_t address, bool apple);
