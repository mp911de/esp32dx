#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint32_t lba;
	uint8_t number;
	uint8_t control;
} OpticalTrack;

typedef struct {
	uint32_t generation;
	uint32_t blocks;
	uint16_t profile;
	uint8_t count;
	OpticalTrack tracks[100];
} OpticalMedia;

void optical_attach(uint8_t address);
void optical_detach(uint8_t address);
int optical_locked(void);
void optical_retry_unlock(void);
bool optical_eject(void);
enum { OPTICAL_REPLY = 3072, OPTICAL_LATER = 1 };
int optical_query(uint32_t generation, const uint8_t* cdb, uint8_t length,
				  uint8_t* data, unsigned size);
bool optical_name(char target[32]);
uint32_t optical_generation(void);
void optical_media(OpticalMedia* target);
int optical_read(uint32_t generation, uint32_t sector, uint8_t* data,
				 uint32_t count);
void optical_on_eject(void (*callback)(void));
void optical_wake(void);
uint8_t optical_address(void);
