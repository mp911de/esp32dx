#pragma once

#include "output.h"

esp_err_t display_ppa_open(const DisplayOutput* screen);
esp_err_t display_ppa_render(const Framebuffer* source,
							 const FramebufferView* view,
							 const DisplayPlacement* placement, bool clear,
							 bool overdrawn, const DisplayRect* uncovered,
							 const DisplayRect* changed, bool hidden,
							 uint16_t* frame);
const char* display_ppa_path(void);
bool display_ppa_pending(void);
bool display_ppa_wait(unsigned int timeout_ms);
bool display_ppa_close(void);
