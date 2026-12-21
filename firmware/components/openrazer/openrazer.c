#include "openrazer.h"

#include <stdint.h>

#include "esp_log.h"
#include "lighting.h"
#include "mood.h"
#include "splash.h"

enum {
	EASE = 2,
	LOGO = 0,
	WHEEL = 1,
	BADGES = 2,
	RING = RAZER_LEDS - BADGES,
	FULL = 255,
	SAMPLE_MS = 100,
	SAMPLE_EVERY = SAMPLE_MS / RAZER_PERIOD_MS
};

static const uint8_t BAR[PICTURE_MOOD_CHANNELS] = {0x00, 0x00, 0xA8};
static const char* const TAG = "razer";
static Framebuffer* source;
static unsigned (*read_years)(void);

static const PictureMood* mood(void) {
	static PictureMood colours;
	static uint32_t sampled;
	static unsigned calls;

	FramebufferView view;
	if (calls++ % SAMPLE_EVERY == 0 && source != NULL &&
		framebuffer_read_begin(source, &view)) {
		if (view.number != sampled) {
			picture_mood(&view, &colours);
			sampled = view.number;
		}
		framebuffer_read_end(source);
	}
	return &colours;
}

static uint8_t eased(uint8_t shown, unsigned wanted) {
	const int gap = (int)wanted - (int)shown;
	return gap > -EASE && gap < EASE ? (uint8_t)wanted
									 : (uint8_t)(shown + (gap / EASE));
}

void razer_render_frame(RazerColour leds[RAZER_LEDS]) {
	static uint8_t shown[RAZER_LEDS][PICTURE_MOOD_CHANNELS];
	const unsigned years = read_years();
	const bool starting = years < SPLASH_YEARS;
	const PictureMood* colours = starting ? NULL : mood();
	const unsigned filled = (years * RING * FULL) / SPLASH_YEARS;
	for (unsigned led = 0; led < RAZER_LEDS; led++) {
		const uint8_t* colour = starting       ? BAR
								: led == LOGO  ? colours->logo
								: led == WHEEL ? colours->wheel
											   : colours->ring;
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

void razer_initial_response(const uint8_t* reply, size_t size) {
	if (size != RAZER_REPORT_SIZE) {
		ESP_LOGW(TAG, "Basilisk V3 lights gave no reply");
	} else if (razer_response_accepted(reply, size)) {
		ESP_LOGI(TAG, "Basilisk V3 lights took the first frame, status %02x",
				 reply[0]);
	} else {
		ESP_LOGW(TAG, "Basilisk V3 lights answered status %02x", reply[0]);
	}
}

void openrazer_start(Framebuffer* framebuffer,
					 unsigned (*startup_years)(void)) {
	source = framebuffer;
	read_years = startup_years;
	razer_usb_start();
}
