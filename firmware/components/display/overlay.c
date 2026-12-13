#include "overlay.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "esp_cache.h"
#include "esp_log.h"
#include "esp_timer.h"

enum {
	SCALE = 3,
	GLYPH_WIDTH = 5,
	GLYPH_HEIGHT = 7,
	ADVANCE = 6,
	PAD = 2,
	MARGIN = 8,
	TEXT_LENGTH = 16,
	BOX_WIDTH = (TEXT_LENGTH * ADVANCE - 1 + 2 * PAD) * SCALE,
	BOX_HEIGHT = (GLYPH_HEIGHT + 2 * PAD) * SCALE,
	PERIOD_US = 1000000
};

static const uint16_t ink = 0x6d87;
static const uint16_t paper = 0x0000;
static const char* const tag = "overlay";

typedef struct {
	char letter;
	uint8_t rows[GLYPH_HEIGHT];
} Glyph;

static const Glyph glyphs[] = {
	{'0', {0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e}},
	{'1', {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e}},
	{'2', {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f}},
	{'3', {0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e}},
	{'4', {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02}},
	{'5', {0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e}},
	{'6', {0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e}},
	{'7', {0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
	{'8', {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e}},
	{'9', {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c}},
	{'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x0c}},
	{'F', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}},
	{'M', {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11}},
	{'P', {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10}},
	{'S', {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}}};

static char text[TEXT_LENGTH + 1];
static uint32_t pictures;
static uint32_t counted;
static uint32_t last_render_us;
static int64_t window_us;

static const uint8_t* glyph_rows(char letter) {
	for (size_t i = 0; i < sizeof(glyphs) / sizeof(glyphs[0]); i++) {
		if (glyphs[i].letter == letter) {
			return glyphs[i].rows;
		}
	}
	return NULL;
}

static bool inked(unsigned int x, unsigned int y) {
	if (x < PAD || y < PAD || y >= PAD + GLYPH_HEIGHT) {
		return false;
	}
	const unsigned int cell = (x - PAD) / ADVANCE;
	const unsigned int column = (x - PAD) % ADVANCE;
	if (cell >= TEXT_LENGTH || column >= GLYPH_WIDTH) {
		return false;
	}
	const uint8_t* rows = glyph_rows(text[cell]);
	return rows && (rows[y - PAD] >> (GLYPH_WIDTH - 1U - column)) & 1U;
}

static size_t place(DisplaySize output, DisplayRotation rotation,
					unsigned int x, unsigned int y) {
	if (rotation == DISPLAY_ROTATION_90) {
		return (size_t)x * output.width + (output.width - 1U - y);
	}
	if (rotation == DISPLAY_ROTATION_270) {
		return (size_t)(output.height - 1U - x) * output.width + y;
	}
	return (size_t)y * output.width + x;
}

static void format(uint32_t fps) {
	const uint32_t tenths = (last_render_us + 50U) / 100U;
	const unsigned int whole =
		tenths / 10U > 999U ? 999U : (unsigned int)(tenths / 10U);
	(void)snprintf(text, sizeof(text), "%3u FPS %3u.%u MS",
				   fps > 999U ? 999U : (unsigned int)fps, whole,
				   (unsigned int)(tenths % 10U));
}

static bool measure(void) {
	const int64_t now = esp_timer_get_time();
	if (window_us == 0) {
		window_us = now;
		counted = pictures;
		format(0);
		return true;
	}
	const int64_t elapsed = now - window_us;
	if (elapsed < PERIOD_US) {
		return false;
	}
	const uint64_t shown = pictures - counted;
	format((uint32_t)((shown * PERIOD_US + (uint64_t)elapsed / 2U) /
					  (uint64_t)elapsed));
	window_us = now;
	counted = pictures;
	return true;
}

static void stamp(uint16_t* frame, DisplaySize output,
				  DisplayRotation rotation) {
	const bool turned = rotation != DISPLAY_ROTATION_0;
	const unsigned int across = turned ? output.height : output.width;
	const unsigned int down = turned ? output.width : output.height;
	if (across < MARGIN + BOX_WIDTH || down < MARGIN + BOX_HEIGHT) {
		return;
	}
	size_t first = SIZE_MAX;
	size_t last = 0;
	for (unsigned int y = 0; y < BOX_HEIGHT; y++) {
		for (unsigned int x = 0; x < BOX_WIDTH; x++) {
			const size_t at = place(output, rotation, MARGIN + x, MARGIN + y);
			frame[at] = inked(x / SCALE, y / SCALE) ? ink : paper;
			first = at < first ? at : first;
			last = at > last ? at : last;
		}
	}
	const esp_err_t result = esp_cache_msync(
		frame + first, (last - first + 1U) * sizeof(*frame),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Frame rate sync failed: %s", esp_err_to_name(result));
	}
}

void display_overlay_drawn(uint16_t* frame, DisplaySize output,
						   DisplayRotation rotation, uint32_t render_us) {
	pictures++;
	last_render_us = render_us;
	(void)measure();
	stamp(frame, output, rotation);
}

void display_overlay_kept(uint16_t* frame, DisplaySize output,
						  DisplayRotation rotation) {
	if (measure()) {
		stamp(frame, output, rotation);
	}
}
