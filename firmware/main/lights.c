#include "lights.h"

#include <stdint.h>

#include "guest.h"
#include "mood.h"
#include "razer.h"
#include "splash.h"

enum {
	EASE = 2,
	BADGES = 2,
	RING = RAZER_LEDS - BADGES,
	FULL = 255,
	SAMPLE_MS = 100,
	SAMPLE_EVERY = SAMPLE_MS / RAZER_PERIOD_MS
};

static const uint8_t BAR[PICTURE_MOOD_CHANNELS] = {0x00, 0x00, 0xA8};

static const uint8_t* mood(void) {
	static uint8_t colour[PICTURE_MOOD_CHANNELS];
	static unsigned calls;
	Picture* picture = guest_picture();
	PictureView view;
	if (calls++ % SAMPLE_EVERY == 0 && picture != NULL &&
		picture_read_begin(picture, &view)) {
		picture_mood(&view, colour);
		picture_read_end(picture);
	}
	return colour;
}

static uint8_t eased(uint8_t shown, unsigned wanted) {
	const int gap = (int)wanted - (int)shown;
	return gap > -EASE && gap < EASE ? (uint8_t)wanted
									 : (uint8_t)(shown + (gap / EASE));
}

static void paint(void* context, RazerColour leds[RAZER_LEDS]) {
	(void)context;
	static uint8_t shown[RAZER_LEDS][PICTURE_MOOD_CHANNELS];
	const unsigned years = guest_startup_years();
	const bool starting = years < SPLASH_YEARS;
	const uint8_t* colour = starting ? BAR : mood();
	const unsigned filled = (years * RING * FULL) / SPLASH_YEARS;
	for (unsigned led = 0; led < RAZER_LEDS; led++) {
		const unsigned before = (RAZER_LEDS - 1 - led) * FULL;
		const unsigned level =
			!starting || led < BADGES || filled >= before + FULL ? FULL
			: filled > before ? filled - before
							  : 0;
		for (int channel = 0; channel < PICTURE_MOOD_CHANNELS; channel++) {
			shown[led][channel] =
				eased(shown[led][channel], (colour[channel] * level) / FULL);
		}
		leds[led] = (RazerColour){shown[led][0], shown[led][1], shown[led][2]};
	}
}

void lights_start(void) { (void)razer_start(paint, NULL); }
