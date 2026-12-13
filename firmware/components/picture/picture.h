#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	const uint32_t* pixels;
	unsigned int width;
	unsigned int height;
	size_t stride;
	uint32_t number;
} PictureView;

typedef void PictureListener(void* context);

typedef struct {
	uint32_t* canvas;
	size_t stride;
	atomic_uint lease;
	atomic_uint drawn;
	atomic_uint skipped;
	PictureView shown;
	PictureListener* listener;
	void* listener_context;
} Picture;

void picture_init(Picture* picture, uint32_t* canvas, size_t stride);
void picture_listen(Picture* picture, PictureListener* listener, void* context);
bool picture_draw_begin(Picture* picture);
void picture_draw_end(Picture* picture, int x, int y, int width, int height);
bool picture_read_begin(Picture* picture, PictureView* view);
void picture_read_end(Picture* picture);
