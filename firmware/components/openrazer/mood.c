#include "mood.h"

enum {
	COLUMNS = 32,
	ROWS = 24,
	HUES = 12,
	SECTOR = 256,
	SECTORS = 6,
	HUE_WIDTH = SECTOR * SECTORS / HUES,
	QUIET = 32,
	FAINT = 4,
};

typedef struct {
	uint32_t weight;
	uint32_t sum[PICTURE_MOOD_CHANNELS];
} Share;

static unsigned hue(int red, int green, int blue, int high, int chroma) {
	int turn = (4 * SECTOR) + (((red - green) * SECTOR) / chroma);
	if (high == red) {
		turn = ((green - blue) * SECTOR) / chroma;
	} else if (high == green) {
		turn = (2 * SECTOR) + (((blue - red) * SECTOR) / chroma);
	}
	if (turn < 0) {
		turn += SECTORS * SECTOR;
	}
	return (unsigned)((turn + (HUE_WIDTH / 2)) / HUE_WIDTH) % HUES;
}

void picture_mood(const FramebufferView* view,
				  uint8_t rgb[PICTURE_MOOD_CHANNELS]) {
	Share all = {0};
	Share hues[HUES] = {0};
	if (view->pixels != NULL && view->width != 0 && view->height != 0) {
		for (unsigned row = 0; row < ROWS; row++) {
			const uint16_t* line =
				view->pixels +
				((size_t)(((2 * row) + 1) * view->height / (2 * ROWS)) *
				 view->stride);
			for (unsigned column = 0; column < COLUMNS; column++) {
				const uint32_t pixel = framebuffer_rgb888(
					line[((2 * column) + 1) * view->width / (2 * COLUMNS)]);
				const int channels[PICTURE_MOOD_CHANNELS] = {
					(int)((pixel >> 16) & 0xFFU), (int)((pixel >> 8) & 0xFFU),
					(int)(pixel & 0xFFU)};
				int high = channels[0];
				int low = channels[0];
				for (int channel = 1; channel < PICTURE_MOOD_CHANNELS;
					 channel++) {
					high = channels[channel] > high ? channels[channel] : high;
					low = channels[channel] < low ? channels[channel] : low;
				}
				const int chroma = high - low;
				Share* share = chroma < QUIET
								   ? NULL
								   : &hues[hue(channels[0], channels[1],
											   channels[2], high, chroma)];
				all.weight++;
				for (int channel = 0; channel < PICTURE_MOOD_CHANNELS;
					 channel++) {
					all.sum[channel] += (uint32_t)channels[channel];
					if (share != NULL) {
						share->sum[channel] +=
							(uint32_t)(channels[channel] * chroma);
					}
				}
				if (share != NULL) {
					share->weight += (uint32_t)chroma;
				}
			}
		}
	}
	const Share* chosen = &hues[0];
	for (int index = 1; index < HUES; index++) {
		if (hues[index].weight > chosen->weight) {
			chosen = &hues[index];
		}
	}
	if (chosen->weight < all.weight * FAINT) {
		chosen = &all;
	}
	for (int channel = 0; channel < PICTURE_MOOD_CHANNELS; channel++) {
		rgb[channel] = chosen->weight != 0
						   ? (uint8_t)(chosen->sum[channel] / chosen->weight)
						   : 0;
	}
}
