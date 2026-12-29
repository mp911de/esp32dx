#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bridge.h"
#include "framebuffer.h"
#include "psram.h"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

enum {
	GUEST_CANVAS_WIDTH = 1024,
	GUEST_CANVAS_HEIGHT = 768,
	GUEST_VGA_MEMORY_MB = 2,
	GUEST_STACK = 32768
};

#ifndef BUDGET_GUEST_MEMORY_MB
#if CONFIG_ESP386_BART
#define BUDGET_GUEST_MEMORY_MB 14
#else
#define BUDGET_GUEST_MEMORY_MB 16
#endif
#endif

#define GUEST_CORE_BYTES (512U * 1024U)
#define GUEST_CANVAS_PIXELS ((size_t)GUEST_CANVAS_WIDTH * GUEST_CANVAS_HEIGHT)
#define GUEST_PSRAM_BYTES(memory_mb)                               \
	(((size_t)(memory_mb) + GUEST_VGA_MEMORY_MB) * 1024U * 1024U + \
	 GUEST_CORE_BYTES + GUEST_STACK + PSRAM_HEADER)
#define GUEST_CANVAS_PSRAM_BYTES \
	(GUEST_CANVAS_PIXELS * sizeof(uint16_t) + PSRAM_HEADER)

typedef struct {
	Framebuffer* framebuffer;
	void (*before_boot)(void);
	void (*cpu_abort)(Framebuffer*, uint32_t, uint32_t);
	void (*storage_lost)(Framebuffer*, const char*);
	void (*disk_failed)(Framebuffer*, const char* reason);
	const char* storage_root;
	const char* bios;
	const char* vga_bios;
	const char* disk;
	const char* floppy;
	const char* cdrom;
	const char* version;
	const char* variant;
	void (*address)(char* url, size_t capacity);
	bool (*keyboard)(void);
	const uint8_t* base_mac;
	uint8_t text_rows;
	Bridge* bridge;
	void (*leds)(unsigned ps2_leds);
	void (*user_led)(bool lit);
	void (*sound)(const int16_t* stereo, size_t frames);
} GuestConfig;

const char* guest_start_error(void);
bool guest_start(const GuestConfig* config);
void guest_finish_audio(int16_t* stereo, size_t frames);
const char* guest_save_floppy(void);
