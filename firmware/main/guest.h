#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ethernet.h"
#include "picture.h"
#include "psram.h"
#include "service.h"

enum {
	GUEST_CANVAS_WIDTH = 1024,
	GUEST_CANVAS_HEIGHT = 768,
	GUEST_VGA_MEMORY_MB = 2,
	GUEST_STACK = 32768
};

#define GUEST_CORE_BYTES (512U * 1024U)
#define GUEST_CANVAS_PIXELS ((size_t)GUEST_CANVAS_WIDTH * GUEST_CANVAS_HEIGHT)
#define GUEST_PSRAM_BYTES(memory_mb)                               \
	(((size_t)(memory_mb) + GUEST_VGA_MEMORY_MB) * 1024U * 1024U + \
	 GUEST_CORE_BYTES + GUEST_STACK + PSRAM_HEADER)
#define GUEST_CANVAS_PSRAM_BYTES \
	(GUEST_CANVAS_PIXELS * sizeof(uint32_t) + PSRAM_HEADER)

typedef struct {
	const char* storage_root;
	const char* bios;
	const char* vga_bios;
	const char* disk;
	const char* floppy;
	const char* cdrom;
	const char* version;
	void (*address)(char* url, size_t capacity);
	bool (*keyboard)(void);
	unsigned memory_mb;
	const uint8_t* base_mac;
	Ethernet* ethernet;
	void (*leds)(unsigned ps2_leds);
	void (*user_led)(bool lit);
	void (*sound)(const int16_t* stereo, size_t frames, uint64_t shortfall);
} GuestConfig;

const ServiceSystem* guest_start(const GuestConfig* config);
Picture* guest_picture(void);
void guest_splash_start(void);
void guest_splash_cancel(void);
unsigned guest_startup_years(void);
void guest_picture_shown(void);
