#include "display.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "level-bar.h"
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
	uint16_t* source = malloc(source_stride * picture.height * sizeof(*source));
	uint16_t* destination =
		malloc(destination_stride * output.height * sizeof(*destination));
	require(source && destination, "pixel allocation");
	for (unsigned int y = 0; y < picture.height; y++) {
		for (size_t x = 0; x < source_stride; x++) {
			source[y * source_stride + x] =
				framebuffer_rgb565(colour((unsigned int)x, y));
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
				const unsigned int u = (unsigned int)x - placement.x;
				const unsigned int v = y - placement.y;
				unsigned int sx = u * 16U / placement.scale_x;
				unsigned int sy = v * 16U / placement.scale_y;
				if (rotation == DISPLAY_ROTATION_90) {
					sx = v * 16U / placement.scale_x;
					sy = picture.height - 1 - u * 16U / placement.scale_y;
				} else if (rotation == DISPLAY_ROTATION_270) {
					sx = picture.width - 1 - v * 16U / placement.scale_x;
					sy = u * 16U / placement.scale_y;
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

static void level_bars(const LevelBar* bar, DisplaySize screen) {
	const DisplayRotation rotations[] = {
		DISPLAY_ROTATION_0, DISPLAY_ROTATION_90, DISPLAY_ROTATION_270};
	const size_t total = (size_t)screen.width * screen.height;
	uint16_t* upright = malloc(total * sizeof(*upright));
	uint16_t* turned = malloc(total * sizeof(*turned));
	require(upright && turned, "level bar allocation");
	for (size_t i = 0; i < sizeof(rotations) / sizeof(*rotations); i++) {
		const DisplayRotation rotation = rotations[i];
		const DisplaySize output =
			rotation == DISPLAY_ROTATION_0
				? screen
				: (DisplaySize){screen.height, screen.width};
		uint16_t* frame = i == 0 ? upright : turned;
		for (size_t at = 0; at < total; at++) {
			frame[at] = 0x5aa5;
		}
		const LevelBarSpan span = level_bar_draw(bar, frame, output, rotation);
		require(span.count > 0 && span.first + span.count <= total,
				"a level bar fits the screen");
		for (size_t at = 0; at < total; at++) {
			require((at >= span.first && at < span.first + span.count) ||
						frame[at] == 0x5aa5,
					"a level bar reports every pixel that it draws");
		}
		for (unsigned int y = 0; i > 0 && y < screen.height; y++) {
			for (unsigned int x = 0; x < screen.width; x++) {
				require(turned[display_pixel(output, rotation, x, y)] ==
							upright[(size_t)y * screen.width + x],
						"a turned level bar shows the upright picture");
			}
		}
	}
	free(upright);
	free(turned);
}

static void parts_around(DisplaySize picture, DisplaySize output,
						 DisplayRotation rotation) {
	DisplayPlacement placement;
	require(display_place(picture, output, rotation, &placement),
			"placement around a level bar");
	const DisplayRect bar = level_bar_place(output, rotation);
	const size_t total = (size_t)output.width * output.height;
	uint8_t* covered = calloc(total, 1);
	uint8_t* under = calloc(total, 1);
	require(covered && under, "coverage allocation");
	for (unsigned int y = 0; y < bar.height; y++) {
		for (unsigned int x = 0; x < bar.width; x++) {
			under[display_pixel(output, rotation, bar.x + x, bar.y + y)] = 1;
		}
	}
	for (int whole = 0; whole < 2; whole++) {
		memset(covered, 0, total);
		DisplayPart parts[DISPLAY_PARTS];
		const size_t count =
			display_parts(&placement, whole ? NULL : &bar, parts);
		require(!whole || count == 1, "without a bar the picture is one part");
		for (size_t i = 0; i < count; i++) {
			const DisplayRect from = parts[i].picture;
			const bool turned = rotation != DISPLAY_ROTATION_0;
			const unsigned int across = from.width * placement.scale_x / 16U;
			const unsigned int down = from.height * placement.scale_y / 16U;
			for (unsigned int v = 0; v < (turned ? across : down); v++) {
				for (unsigned int u = 0; u < (turned ? down : across); u++) {
					const unsigned int x = parts[i].x + u - placement.x;
					const unsigned int y = parts[i].y + v - placement.y;
					require(x < placement.width && y < placement.height,
							"a part stays inside the picture");
					const unsigned int part_x =
						(turned ? v : u) * 16U / placement.scale_x;
					const unsigned int part_y =
						(turned ? u : v) * 16U / placement.scale_y;
					const unsigned int full_x =
						(turned ? y : x) * 16U / placement.scale_x;
					const unsigned int full_y =
						(turned ? x : y) * 16U / placement.scale_y;
					const bool left = rotation == DISPLAY_ROTATION_270;
					const bool up = rotation == DISPLAY_ROTATION_90;
					const int shown_x =
						(int)(left ? from.x + from.width - 1U - part_x
								   : from.x + part_x);
					const int shown_y =
						(int)(up ? from.y + from.height - 1U - part_y
								 : from.y + part_y);
					const int whole_x =
						(int)(left ? picture.width - 1U - full_x : full_x);
					const int whole_y =
						(int)(up ? picture.height - 1U - full_y : full_y);
					require(abs(shown_x - whole_x) <= 1 &&
								abs(shown_y - whole_y) <= 1,
							"a part shows the pixels of the whole picture");
					covered[(size_t)(parts[i].y + v) * output.width +
							parts[i].x + u]++;
				}
			}
		}
		size_t left_out = 0;
		for (unsigned int y = 0; y < output.height; y++) {
			for (unsigned int x = 0; x < output.width; x++) {
				const size_t at = (size_t)y * output.width + x;
				const bool inside =
					x >= placement.x && x < placement.x + placement.width &&
					y >= placement.y && y < placement.y + placement.height;
				require(covered[at] <= (inside ? 1 : 0) &&
							(whole || !under[at] || covered[at] == 0),
						"a redraw never touches a visible level bar");
				left_out += inside && !under[at] && covered[at] == 0;
			}
		}
		require(whole ? left_out == 0
					  : left_out <= 48U * 2U * (bar.width + bar.height + 96U),
				"a redraw leaves out only the level bar and a thin edge");
	}
	free(covered);
	free(under);
}

static void levels(void) {
	require(display_backlight_percent(START_BRIGHTNESS) == 48,
			"the backlight starts at 48 percent");
	require(display_backlight_percent(0) == 3 &&
				display_backlight_percent(DISPLAY_LEVELS) == 100,
			"the backlight runs from 3 percent, never off, to 100");
	for (unsigned int level = 2; level <= DISPLAY_LEVELS; level++) {
		require(display_backlight_percent(level) >
					display_backlight_percent(level - 1U),
				"each brightness step is brighter");
	}
	const LevelBar bars[] = {{.kind = LEVEL_BAR_BRIGHTNESS, .level = 1},
							 {.kind = LEVEL_BAR_VOLUME, .level = 16},
							 {.kind = LEVEL_BAR_VOLUME, .muted = true}};
	for (size_t i = 0; i < sizeof(bars) / sizeof(*bars); i++) {
		level_bars(&bars[i], (DisplaySize){1280, 720});
		level_bars(&bars[i], (DisplaySize){1920, 1200});
		level_bars(&bars[i], (DisplaySize){640, 480});
	}
	uint16_t pixel = 0;
	require(level_bar_draw(&bars[0], &pixel, (DisplaySize){1, 1},
						   DISPLAY_ROTATION_0)
					.count == 0,
			"a level bar stays off a screen that is too small");
}

int main(void) {
	levels();
	const DisplaySize modes[] = {{320, 200}, {640, 350}, {640, 400}, {640, 480},
								 {720, 400}, {800, 600}, {1024, 768}};
#if CONFIG_ESP386_DISPLAY_ORIGINAL_SHAPE
	const DisplaySize ten_inch[] = {{1600, 1200}, {1600, 1181}, {1600, 1200},
									{1600, 1200}, {1890, 1200}, {1600, 1200},
									{1600, 1200}};
	const DisplaySize five_inch[] = {{960, 712}, {960, 700},  {960, 700},
									 {960, 720}, {1260, 700}, {950, 712}};
#else
	const DisplaySize ten_inch[] = {{1920, 1200}, {1920, 1181}, {1920, 1200},
									{1600, 1200}, {1890, 1200}, {1600, 1200},
									{1600, 1200}};
	const DisplaySize five_inch[] = {{1140, 712}, {1280, 700}, {1120, 700},
									 {960, 720},  {1260, 700}, {950, 712}};
#endif
	for (size_t i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
		parts_around(modes[i], (DisplaySize){1280, 1024}, DISPLAY_ROTATION_0);
		parts_around(modes[i], (DisplaySize){1200, 1920}, DISPLAY_ROTATION_90);
		parts_around(modes[i], (DisplaySize){1200, 1920}, DISPLAY_ROTATION_270);
		if (modes[i].height <= 720) {
			parts_around(modes[i], (DisplaySize){720, 1280},
						 DISPLAY_ROTATION_270);
		}
	}
	for (size_t i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
		DisplayPlacement placement;
		require(display_place(modes[i], (DisplaySize){1280, 1024},
							  DISPLAY_ROTATION_0, &placement),
				"HDMI modes fit");
		require(placement.scale_x == placement.scale_y &&
					placement.scale_x == (i < 4    ? 32U
										  : i == 4 ? 28U
												   : 16U),
				"HDMI text scales as close to double as fits");
		require(placement.width <= 1280 && placement.height <= 1024 &&
					placement.x == (1280 - placement.width) / 2 &&
					placement.y == (1024 - placement.height) / 2,
				"centered bars cover output");
		pixels(modes[i], (DisplaySize){1280, 1024}, DISPLAY_ROTATION_0);
		require(display_place(modes[i], (DisplaySize){1200, 1920},
							  DISPLAY_ROTATION_90, &placement),
				"panel modes fit");
		require(placement.height == ten_inch[i].width &&
					placement.width == ten_inch[i].height,
				"the 10.1 inch panel shows each mode at full height");
		pixels(modes[i], (DisplaySize){1200, 1920}, DISPLAY_ROTATION_90);
		pixels(modes[i], (DisplaySize){1200, 1920}, DISPLAY_ROTATION_270);
	}
	for (size_t i = 0; i < sizeof(five_inch) / sizeof(*five_inch); i++) {
		DisplayPlacement placement;
		require(display_place(modes[i], (DisplaySize){720, 1280},
							  DISPLAY_ROTATION_90, &placement) &&
					placement.height == five_inch[i].width &&
					placement.width == five_inch[i].height,
				"the 5 and 7 inch panels show each mode at full height");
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
				placement.scale_x == 16U && placement.scale_y == 16U,
			"show a low mode native when doubling does not fit");
	require(!display_place((DisplaySize){1, 1}, (DisplaySize){1, 1},
						   DISPLAY_ROTATION_0, NULL),
			"reject absent placement");
	const DisplaySize hdmi = {1280, 1024};
	static uint16_t canvas[1024 * 768];
	const FramebufferView desktop = {canvas, 720, 400, 1024, 7};
	const FramebufferView blank = {NULL, 0, 0, 1024, 8};
	const FramebufferView wide = {canvas, 1024, 2048, 1024, 9};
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
	require(strcmp(display_path(DISPLAY_BLACK), "black") == 0,
			"a black picture names its path without a placement");
	require(strcmp(display_path(DISPLAY_KEEP), "kept") == 0,
			"a kept picture names its path");
	require(strcmp(display_path(DISPLAY_RENDER), "PPA") == 0,
			"rendering names the PPA path");
	const DisplaySize panels[] = {{720, 1280}, {1200, 1920}};
	for (size_t i = 0; i < sizeof(panels) / sizeof(panels[0]); i++) {
		require(display_place((DisplaySize){640, 480}, panels[i],
							  DISPLAY_ROTATION_90, &placement) &&
					placement.width == panels[i].width &&
					placement.height == panels[i].width * 4U / 3U,
				"640x480 turns and fills the short side of the panel");
		require(display_place((DisplaySize){1024, 768}, panels[i],
							  DISPLAY_ROTATION_90,
							  &placement) == (panels[i].width >= 768),
				"1024x768 turns where the panel is at least 768 wide");
	}
	puts(
		"display: exact RGB565 pixels, clockwise90, doubled pixels, centered "
		"black bars, strides and blank pictures passed");
	return 0;
}
