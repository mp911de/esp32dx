#pragma once

#include <stdint.h>

#include "display.h"
#include "sdkconfig.h"

#if CONFIG_ESP386_DISPLAY_FPS
void display_overlay_drawn(uint16_t* frame, DisplaySize output,
						   DisplayRotation rotation, uint32_t render_us);
void display_overlay_kept(uint16_t* frame, DisplaySize output,
						  DisplayRotation rotation);
#else
static inline void display_overlay_drawn(uint16_t* frame, DisplaySize output,
										 DisplayRotation rotation,
										 uint32_t render_us) {
	(void)frame;
	(void)output;
	(void)rotation;
	(void)render_us;
}

static inline void display_overlay_kept(uint16_t* frame, DisplaySize output,
										DisplayRotation rotation) {
	(void)frame;
	(void)output;
	(void)rotation;
}
#endif
