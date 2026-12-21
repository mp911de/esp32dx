#include "mood.h"

enum {
	COLUMNS = 32,
	ROWS = 24,
	CENTRE_START = (COLUMNS + 1) / 3,
	CENTRE_END = COLUMNS - CENTRE_START,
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

typedef struct {
	Share all;
	Share hues[HUES];
} Palette;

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

static void combine(Share* total, const Share* part) {
	total->weight += part->weight;
	for (int channel = 0; channel < PICTURE_MOOD_CHANNELS; channel++) {
		total->sum[channel] += part->sum[channel];
	}
}

static void dominant(const Palette* palette, uint8_t* rgb) {
	const Share* chosen = &palette->hues[0];
	for (int index = 1; index < HUES; index++) {
		if (palette->hues[index].weight > chosen->weight) {
			chosen = &palette->hues[index];
		}
	}
	if (chosen->weight < palette->all.weight * FAINT) {
		chosen = &palette->all;
	}
	for (int channel = 0; channel < PICTURE_MOOD_CHANNELS; channel++) {
		rgb[channel] = chosen->weight != 0
						   ? (uint8_t)(chosen->sum[channel] / chosen->weight)
						   : 0;
	}
}

void picture_mood(const FramebufferView* view, PictureMood* mood) {
	Palette screen = {0}, wheel = {0}, logo = {0};
	if (view->pixels != NULL && view->width != 0 && view->height != 0) {
		for (unsigned row = 0; row < ROWS; row++) {
			Palette* centre = row < ROWS / 3       ? &wheel
							  : row < 2 * ROWS / 3 ? &logo
												   : &screen;
			const uint16_t* line =
				view->pixels +
				((size_t)(((2 * row) + 1) * view->height / (2 * ROWS)) *
				 view->stride);
			for (unsigned column = 0; column < COLUMNS; column++) {
				Palette* palette = column >= CENTRE_START && column < CENTRE_END
									   ? centre
									   : &screen;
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
				Share* share =
					chroma < QUIET
						? NULL
						: &palette->hues[hue(channels[0], channels[1],
											 channels[2], high, chroma)];
				palette->all.weight++;
				for (int channel = 0; channel < PICTURE_MOOD_CHANNELS;
					 channel++) {
					palette->all.sum[channel] += (uint32_t)channels[channel];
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
	dominant(&wheel, mood->wheel);
	dominant(&logo, mood->logo);
	combine(&screen.all, &wheel.all);
	combine(&screen.all, &logo.all);
	for (int index = 0; index < HUES; index++) {
		combine(&screen.hues[index], &wheel.hues[index]);
		combine(&screen.hues[index], &logo.hues[index]);
	}
	dominant(&screen, mood->ring);
}
