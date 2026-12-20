#include "specs.h"

#include <stdio.h>

enum {
	PLL_160 = 160000000,
	PLL_240 = 240000000,
	LANES_MAX = 2,
	LANE_MBPS_MIN = 80,
	LANE_MBPS_MAX = 1500
};

bool spec_from_memory(const VideoSpec* video) {
	return video->pattern == PATTERN_FRAME || video->pattern == PATTERN_WHITE;
}

unsigned int spec_bits(PixelFormat format) {
	return format == FORMAT_565 ? 16 : format == FORMAT_666 ? 18 : 24;
}

uint32_t spec_source_hz(uint32_t clock_hz) {
	return clock_hz == 0				? 0
		   : PLL_160 % clock_hz == 0 ? PLL_160
		   : PLL_240 % clock_hz == 0 ? PLL_240
									 : 0;
}

uint32_t spec_millihertz(const VideoSpec* v) {
	const uint64_t total = (uint64_t)(v->width + v->hfp + v->hsync + v->hbp) *
						   (v->height + v->vfp + v->vsync + v->vbp);
	return (uint32_t)(((uint64_t)v->clock_hz * 1000U + total / 2) / total);
}

uint32_t spec_need_mbps(const VideoSpec* video, unsigned int lanes) {
	const uint64_t bits = (uint64_t)video->clock_hz * spec_bits(video->format);
	const uint64_t per_mbit = (uint64_t)lanes * 1000000U;
	return (uint32_t)((bits + per_mbit - 1) / per_mbit);
}

bool spec_allowed(const VideoSpec* video, const BusSpec* bus, char* why,
				  size_t size) {
	if (bus->lanes < 1 || bus->lanes > LANES_MAX) {
		(void)snprintf(why, size, "lanes %u outside 1..2", bus->lanes);
		return false;
	}
	if (bus->mbps < LANE_MBPS_MIN || bus->mbps > LANE_MBPS_MAX) {
		(void)snprintf(why, size, "lane rate %u outside 80..1500", bus->mbps);
		return false;
	}
	if (spec_source_hz(video->clock_hz) == 0) {
		(void)snprintf(why, size,
					   "pixel clock %lu is not 160 or 240 MHz over a whole number",
					   (unsigned long)video->clock_hz);
		return false;
	}
	const uint32_t need = spec_need_mbps(video, bus->lanes);
	if (need > bus->mbps) {
		(void)snprintf(why, size, "needs %lu Mbps per lane, bus runs %u",
					   (unsigned long)need, bus->mbps);
		return false;
	}
	if (video->mode != MODE_BURST && need != bus->mbps) {
		(void)snprintf(why, size,
					   "non-burst needs a matched lane rate, %lu not %u",
					   (unsigned long)need, bus->mbps);
		return false;
	}
	if (video->format == FORMAT_666 && spec_from_memory(video)) {
		(void)snprintf(why, size, "format 666 works with host patterns only");
		return false;
	}
	return true;
}
