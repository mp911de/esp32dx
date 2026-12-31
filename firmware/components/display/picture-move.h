#pragma once

#include "esp_err.h"
#include "framebuffer.h"

typedef struct {
	uint16_t* (*borrow)(void);
	void (*give_back)(void);
} SpareFrame;

esp_err_t picture_move_open(Framebuffer* framebuffer, SpareFrame hidden);
void picture_move_close(Framebuffer* framebuffer);
