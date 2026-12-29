#pragma once

#include "display.h"
#include "esp_err.h"
#include "pixel-repeat.h"

esp_err_t enlarge_open(void);
void enlarge_rooms(RepeatRoom rooms[REPEAT_ROOMS]);
esp_err_t enlarge(const FramebufferView* view,
				  const DisplayPlacement* placement, bool all, uint16_t* frame);
void enlarge_forget(const uint16_t* frame);
void enlarge_close(void);
