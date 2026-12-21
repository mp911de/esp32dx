#include "es8311-volume.h"

#include "playback.h"

enum { GAIN_0_DB = 191, RETRY_BLOCKS = PCM_RATE / SOUND_BLOCK / 10 };

static const int full_volume_gain = GAIN_0_DB + (int)(SOUND_FULL_VOLUME_DB * 2);
static const int8_t step_db[SOUND_LEVELS + 1] = {0,   -30, -28, -26, -24, -22,
												 -20, -18, -16, -14, -12, -10,
												 -8,  -6,  -4,  -2,  0};

uint8_t es8311_volume_register(unsigned level) {
	if (level == 0) {
		return 0;
	}
	const unsigned known = level < SOUND_LEVELS ? level : SOUND_LEVELS;
	return (uint8_t)(full_volume_gain + step_db[known] * 2);
}

bool es8311_apply_volume(Es8311Volume* volume, unsigned level,
						 bool (*write_gain)(uint8_t)) {
	if (level == volume->requested) {
		if (volume->retry_blocks == 0) {
			return true;
		}
		volume->retry_blocks--;
		if (volume->retry_blocks != 0) {
			return false;
		}
	}
	volume->requested = level;
	if (!write_gain(es8311_volume_register(level))) {
		volume->retry_blocks = RETRY_BLOCKS;
		return false;
	}
	volume->retry_blocks = 0;
	return true;
}
