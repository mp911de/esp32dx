#pragma once

#include <stdint.h>

#include "display.h"
#include "sdkconfig.h"

#if CONFIG_ESP386_DISPLAY_FPS
void fps_overlay_drawn(uint16_t* frame, DisplaySize output,
					   DisplayRotation rotation, uint32_t render_us);
void fps_overlay_kept(uint16_t* frame, DisplaySize output,
					  DisplayRotation rotation);
#endif
