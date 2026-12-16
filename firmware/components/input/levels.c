#include "levels.h"

#include "config.h"

const Levels levels_start = {.brightness = START_BRIGHTNESS,
							 .volume = START_VOLUME};

static unsigned raise_level(unsigned level) {
	return level < LEVELS_MAX ? level + 1 : LEVELS_MAX;
}

void levels_press(Levels* levels, InputMediaKey key) {
	switch (key) {
		case INPUT_BRIGHTNESS_UP:
			levels->brightness = raise_level(levels->brightness);
			break;
		case INPUT_BRIGHTNESS_DOWN:
			if (levels->brightness > 1) {
				levels->brightness--;
			}
			break;
		case INPUT_VOLUME_UP:
			if (!levels->muted) {
				levels->volume = raise_level(levels->volume);
			}
			levels->muted = false;
			break;
		case INPUT_VOLUME_DOWN:
			if (levels->volume > 1) {
				levels->volume--;
			} else {
				levels->muted = true;
			}
			break;
		case INPUT_MUTE:
			levels->muted = !levels->muted;
			break;
		default:
			break;
	}
}
