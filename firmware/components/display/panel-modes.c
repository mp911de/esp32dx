/* SPDX-License-Identifier: GPL-2.0
 * Panel rows for the Raspberry Pi Touch Display 2. Init tables and timing
 * from the Raspberry Pi Linux drivers/gpu/drm/panel/panel-ilitek-ili9881c.c
 * (rpi_7inch_init, rpi_7inch_default_mode) and panel-ilitek-ili79600a.c
 * (rpi_10_1_inch_init, rpi_10_1_inch_default_mode), branch rpi-6.18.y at
 * commit 7b0090ac2e6e. The 5 inch row and its
 * table ili9881-5inch.inc are taken unchanged from the airgrep firmware
 * rpi_touch_display_2.cpp, which took the table from rpi_5inch_init.
 */
#include "panel-modes.h"

static const uint8_t five_inch[][2] = {
#include "ili9881-5inch.inc"
};

static const uint8_t seven_inch[][2] = {
#include "ili9881-7inch.inc"
};

static const uint8_t ten_inch[] = {
#include "ili79600a-10inch.inc"
};

const DisplayPanel display_panels[DISPLAY_PANEL_COUNT] = {
	{.mode = {.name = "Touch Display 2 5 inch",
			  .width = 720,
			  .height = 1280,
			  .hfp = 110,
			  .hsync = 2,
			  .hbp = 105,
			  .vfp = 100,
			  .vsync = 2,
			  .vbp = 100,
			  .clock_hz = 80000000,
			  .lanes = 2,
			  .lane_mbps = 1000,
			  .frames = 2,
			  .rotation = DISPLAY_ROTATION_90},
	 .touch = DISPLAY_PANEL_TOUCH_GT911,
	 .pairs = five_inch,
	 .pair_count = sizeof(five_inch) / sizeof(five_inch[0])},
	{.mode = {.name = "Touch Display 2 7 inch",
			  .width = 720,
			  .height = 1280,
			  .hfp = 239,
			  .hsync = 33,
			  .hbp = 50,
			  .vfp = 20,
			  .vsync = 2,
			  .vbp = 30,
			  .clock_hz = 80000000,
			  .lanes = 2,
			  .lane_mbps = 1000,
			  .frames = 2,
			  .rotation = DISPLAY_ROTATION_90},
	 .touch = DISPLAY_PANEL_TOUCH_GT911,
	 .pairs = seven_inch,
	 .pair_count = sizeof(seven_inch) / sizeof(seven_inch[0])},
	{.mode = {.name = "Touch Display 2 10.1 inch",
			  .width = 1200,
			  .height = 1920,
			  .hfp = 28,
			  .hsync = 10,
			  .hbp = 30,
			  .vfp = 238,
			  .vsync = 4,
			  .vbp = 28,
			  .clock_hz = 80000000,
			  .lanes = 2,
			  .lane_mbps = 1200,
			  .frames = 1,
			  .rotation = DISPLAY_ROTATION_90},
	 .touch = DISPLAY_PANEL_TOUCH_ILI79600A,
	 .stream = ten_inch,
	 .stream_bytes = sizeof(ten_inch),
	 .soft_reset = true}};

uint32_t display_mode_millihertz(const DisplayMode* mode) {
	const uint64_t total =
		(uint64_t)(mode->width + mode->hfp + mode->hsync + mode->hbp) *
		(mode->height + mode->vfp + mode->vsync + mode->vbp);
	return total ? (uint32_t)((uint64_t)mode->clock_hz * 1000U / total) : 0;
}

uint32_t display_mode_lane_need_mbps(const DisplayMode* mode) {
	const uint64_t bits = (uint64_t)mode->clock_hz * 24U;
	const uint64_t per_lane = mode->lanes ? bits / mode->lanes : UINT64_MAX;
	return (uint32_t)((per_lane + 999999U) / 1000000U);
}
