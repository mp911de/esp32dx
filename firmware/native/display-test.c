#include "display.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "panel-modes.h"
#include "port-display.h"

static void require(bool condition, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL display: %s\n", message);
		exit(1);
	}
}

static uint32_t colour(unsigned int x, unsigned int y) {
	return ((x * 53U + y * 17U) & 255U) << 16 |
		   ((x * 11U + y * 71U) & 255U) << 8 | ((x * 97U + y * 31U) & 255U);
}

static uint16_t rgb565(uint32_t value) {
	unsigned int red = (value >> 16) / 8;
	unsigned int green = ((value >> 8) & 255U) / 4;
	unsigned int blue = (value & 255U) / 8;
	return (uint16_t)(red * 2048U + green * 32U + blue);
}

static void pixels(DisplaySize picture, DisplaySize output,
				   DisplayRotation rotation) {
	const size_t source_stride = picture.width + 3;
	const size_t destination_stride = output.width + 5;
	uint32_t* source = malloc(source_stride * picture.height * sizeof(*source));
	uint16_t* destination =
		malloc(destination_stride * output.height * sizeof(*destination));
	require(source && destination, "pixel allocation");
	for (unsigned int y = 0; y < picture.height; y++) {
		for (size_t x = 0; x < source_stride; x++) {
			source[y * source_stride + x] = colour((unsigned int)x, y);
		}
	}
	for (size_t i = 0; i < destination_stride * output.height; i++) {
		destination[i] = 0x5aa5;
	}
	DisplayPlacement placement;
	require(display_place(picture, output, rotation, &placement), "placement");
	require(display_blit_rgb565(&placement, source, source_stride, destination,
								destination_stride),
			"reference blit");
	for (unsigned int y = 0; y < output.height; y++) {
		for (size_t x = 0; x < destination_stride; x++) {
			uint16_t expected = 0;
			if (x >= output.width) {
				expected = 0x5aa5;
			} else if (x >= placement.x && x < placement.x + placement.width &&
					   y >= placement.y && y < placement.y + placement.height) {
				unsigned int u = ((unsigned int)x - placement.x) * 16U /
								 placement.sixteenths;
				unsigned int v = (y - placement.y) * 16U / placement.sixteenths;
				unsigned int sx = u;
				unsigned int sy = v;
				if (rotation == DISPLAY_ROTATION_90) {
					sx = v;
					sy = picture.height - 1 - u;
				} else if (rotation == DISPLAY_ROTATION_270) {
					sx = picture.width - 1 - v;
					sy = u;
				}
				expected = rgb565(colour(sx, sy));
			}
			require(destination[y * destination_stride + x] == expected,
					"exact colour, clockwise rotation, nearest doubling and "
					"black bars");
		}
	}
	require(!display_blit_rgb565(&placement, source, picture.width - 1,
								 destination, destination_stride),
			"reject short source stride");
	require(!display_blit_rgb565(&placement, source, source_stride, destination,
								 output.width - 1),
			"reject short output stride");
	require(!display_blit_rgb565(&placement, source, SIZE_MAX, destination,
								 destination_stride),
			"reject source overflow");
	require(!display_blit_rgb565(&placement, source, source_stride, destination,
								 SIZE_MAX),
			"reject output overflow");
	free(source);
	free(destination);
}

int main(void) {
	const DisplaySize modes[] = {{320, 200}, {640, 350}, {640, 400}, {640, 480},
								 {720, 400}, {800, 600}, {1024, 768}};
	for (size_t i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
		DisplayPlacement placement;
		require(display_place(modes[i], (DisplaySize){1280, 1024},
							  DISPLAY_ROTATION_0, &placement),
				"HDMI modes fit");
		require(placement.scale == (i < 4 ? 2U : 1U),
				"HDMI low modes double, text fits, VBE native");
		require(placement.sixteenths == (i < 4    ? 32U
										 : i == 4 ? 28U
												  : 16U),
				"HDMI text scales as close to double as fits");
		require(
			placement.left + placement.width + placement.right == 1280 &&
				placement.top + placement.height + placement.bottom == 1024 &&
				placement.right - placement.left <= 1 &&
				placement.bottom - placement.top <= 1,
			"centered bars cover output");
		pixels(modes[i], (DisplaySize){1280, 1024}, DISPLAY_ROTATION_0);
		require(display_place(modes[i], (DisplaySize){1200, 1920},
							  DISPLAY_ROTATION_90, &placement),
				"panel modes fit");
		require(placement.scale == (i < 5 ? 2U : 1U),
				"panel text doubles, VBE native");
		pixels(modes[i], (DisplaySize){1200, 1920}, DISPLAY_ROTATION_90);
		pixels(modes[i], (DisplaySize){1200, 1920}, DISPLAY_ROTATION_270);
	}
	const unsigned int five_inch[] = {32, 32, 28, 24, 28, 16};
	for (size_t i = 0; i < sizeof(five_inch) / sizeof(*five_inch); i++) {
		DisplayPlacement placement;
		require(display_place(modes[i], (DisplaySize){720, 1280},
							  DISPLAY_ROTATION_90, &placement) &&
					placement.sixteenths == five_inch[i],
				"5 inch panel scales as close to double as fits");
		pixels(modes[i], (DisplaySize){720, 1280}, DISPLAY_ROTATION_90);
		pixels(modes[i], (DisplaySize){720, 1280}, DISPLAY_ROTATION_270);
	}
	pixels((DisplaySize){7, 5}, (DisplaySize){19, 17}, DISPLAY_ROTATION_0);
	pixels((DisplaySize){7, 5}, (DisplaySize){17, 19}, DISPLAY_ROTATION_90);
	pixels((DisplaySize){7, 5}, (DisplaySize){17, 19}, DISPLAY_ROTATION_270);
	DisplayPlacement placement;
	require(!display_place((DisplaySize){0, 1}, (DisplaySize){1, 1},
						   DISPLAY_ROTATION_0, &placement),
			"reject empty picture");
	require(!display_place((DisplaySize){1, 1}, (DisplaySize){0, 1},
						   DISPLAY_ROTATION_0, &placement),
			"reject empty output");
	require(!display_place((DisplaySize){1, 1}, (DisplaySize){1, 1},
						   (DisplayRotation)45, &placement),
			"reject non-right angle");
	require(
		!display_place((DisplaySize){UINT_MAX, UINT_MAX}, (DisplaySize){1, 1},
					   DISPLAY_ROTATION_90, &placement),
		"reject oversized picture");
	require(display_place((DisplaySize){640, 480}, (DisplaySize){640, 480},
						  DISPLAY_ROTATION_0, &placement) &&
				placement.sixteenths == 16U,
			"show a low mode native when doubling does not fit");
	require(!display_place((DisplaySize){1, 1}, (DisplaySize){1, 1},
						   DISPLAY_ROTATION_0, NULL),
			"reject absent placement");
	const DisplaySize hdmi = {1280, 1024};
	static uint32_t canvas[1024 * 768];
	const PictureView desktop = {canvas, 720, 400, 1024, 7};
	const PictureView blank = {NULL, 0, 0, 1024, 8};
	const PictureView wide = {canvas, 1024, 2048, 1024, 9};
	require(display_step(&desktop, 6, hdmi, DISPLAY_ROTATION_0, &placement) ==
				DISPLAY_RENDER,
			"a new picture renders");
	require(display_step(&desktop, 7, hdmi, DISPLAY_ROTATION_0, &placement) ==
				DISPLAY_KEEP,
			"the shown picture stays");
	require(display_step(&blank, 7, hdmi, DISPLAY_ROTATION_0, &placement) ==
				DISPLAY_BLACK,
			"a new blank picture clears the monitor once");
	require(display_step(&blank, 8, hdmi, DISPLAY_ROTATION_0, &placement) ==
				DISPLAY_KEEP,
			"the shown blank picture stays");
	require(display_step(&wide, 8, hdmi, DISPLAY_ROTATION_0, &placement) ==
				DISPLAY_BLACK,
			"a picture that does not fit clears the monitor once");
	require(strcmp(display_path(DISPLAY_BLACK, NULL), "black") == 0,
			"a black picture names its path without a placement");
	display_step(&desktop, 6, hdmi, DISPLAY_ROTATION_0, &placement);
	require(strcmp(display_path(DISPLAY_RENDER, &placement), "PPA") == 0,
			"a 720x400 picture names the PPA path");
	for (unsigned int i = 0; i < DISPLAY_PANEL_COUNT; i++) {
		const DisplayPanel* row = &display_panels[i];
		const DisplayMode* mode = &row->mode;
		const uint64_t htotal =
			mode->width + mode->hfp + mode->hsync + mode->hbp;
		const uint64_t vtotal =
			mode->height + mode->vfp + mode->vsync + mode->vbp;
		const uint32_t millihertz = display_mode_millihertz(mode);
		require(millihertz == mode->clock_hz * 1000ULL / (htotal * vtotal),
				"a panel refresh follows its totals and pixel clock");
		require(millihertz >= 28000 && millihertz <= 61000,
				"a panel refreshes between 28 and 61 Hz");
		require(mode->lanes == 2, "a panel runs on the two DSI lanes");
		require(display_mode_lane_need_mbps(mode) <= mode->lane_mbps &&
					mode->lane_mbps <= 1500,
				"a panel lane rate carries its RGB888 pixels within 1.5 Gbps");
		require(mode->width <= DISPLAY_PANEL_MAX_WIDTH &&
					mode->height <= DISPLAY_PANEL_MAX_HEIGHT,
				"the frame memory holds the largest panel");
		require((size_t)mode->frames * mode->width * mode->height <=
						DISPLAY_PANEL_MAX_FRAME_PIXELS &&
					(size_t)mode->frames * mode->width * mode->height * 2U <=
						DISPLAY_PORT_PSRAM_BYTES &&
					(mode->frames == 1 || mode->frames == 2),
				"the claimed frames fit the display budget");
		require((row->pairs != NULL) != (row->stream != NULL),
				"a panel has one init table");
		require(row->pairs ? row->pairs[0][0] == 0xff
						   : row->stream[0] == 4 && row->stream[1] == 0xff,
				"an init table starts with a page switch");
		for (size_t at = 0; row->stream && at < row->stream_bytes;
			 at += 1U + row->stream[at]) {
			require(row->stream[at] > 0 &&
						at + 1U + row->stream[at] <= row->stream_bytes,
					"an init stream holds whole commands");
		}
		DisplayPlacement placement;
		require(display_place((DisplaySize){640, 480},
							  (DisplaySize){mode->width, mode->height},
							  mode->rotation, &placement) &&
					placement.sixteenths ==
						(mode->width >= 960 ? 32U : mode->width * 16U / 480U),
				"640x480 turns and scales as close to double as the panel "
				"allows");
		require(
			display_place((DisplaySize){1024, 768},
						  (DisplaySize){mode->width, mode->height},
						  mode->rotation, &placement) == (mode->width >= 768),
			"1024x768 turns at native size where the panel is 768 wide");
		printf(
			"display: %s %ux%u %u.%03u Hz, lane need %u of %u Mbps, "
			"frames %zu of %zu bytes\n",
			mode->name, mode->width, mode->height, millihertz / 1000U,
			millihertz % 1000U, display_mode_lane_need_mbps(mode),
			mode->lane_mbps,
			(size_t)mode->frames * mode->width * mode->height * 2U,
			(size_t)DISPLAY_PORT_PSRAM_BYTES);
	}
	puts(
		"display: exact RGB565 pixels, clockwise90, doubled pixels, centered "
		"black bars, strides and blank pictures passed");
	return 0;
}
