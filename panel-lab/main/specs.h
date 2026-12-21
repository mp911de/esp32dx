#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { RESET_5MS, RESET_120MS } ResetTiming;

typedef enum { MODE_BURST, MODE_PULSES, MODE_EVENTS } SyncMode;

typedef enum { FORMAT_565, FORMAT_666, FORMAT_888 } PixelFormat;

typedef enum {
	PATTERN_BARS,
	PATTERN_HBARS,
	PATTERN_BER,
	PATTERN_FRAME,
	PATTERN_WHITE,
	PATTERN_RAMP
} Pattern;

typedef struct {
	unsigned int lanes;
	unsigned int mbps;
	bool clock_hs;
} BusSpec;

typedef struct {
	uint32_t clock_hz;
	unsigned int width;
	unsigned int height;
	unsigned int hfp;
	unsigned int hsync;
	unsigned int hbp;
	unsigned int vfp;
	unsigned int vsync;
	unsigned int vbp;
	SyncMode mode;
	PixelFormat format;
	Pattern pattern;
	bool frame_ack;
} VideoSpec;

bool spec_from_memory(const VideoSpec* video);
void spec_pack(PixelFormat format, uint8_t* pixels, size_t at, uint32_t rgb);
unsigned int spec_bits(PixelFormat format);
uint32_t spec_source_hz(uint32_t clock_hz);
uint32_t spec_millihertz(const VideoSpec* video);
uint32_t spec_need_mbps(const VideoSpec* video, unsigned int lanes);
bool spec_allowed(const VideoSpec* video, const BusSpec* bus, char* why,
				  size_t size);
