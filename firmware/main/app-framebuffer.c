#include "app-framebuffer.h"

#include <string.h>

#include "guest.h"
#include "psram.h"

Framebuffer* app_framebuffer_create(void) {
	static Framebuffer framebuffer;
	const size_t bytes = GUEST_CANVAS_PIXELS * sizeof(uint16_t);
	uint16_t* canvas = psram_take(PSRAM_CANVAS, bytes);
	if (canvas == NULL) {
		return NULL;
	}
	memset(canvas, 0, bytes);
	framebuffer_init(&framebuffer, canvas, GUEST_CANVAS_WIDTH);
	return &framebuffer;
}
