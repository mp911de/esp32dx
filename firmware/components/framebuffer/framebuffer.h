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
} FramebufferView;

typedef void FramebufferListener(void* context);

typedef struct {
	uint32_t* canvas;
	size_t stride;
	atomic_uint lease;
	atomic_uint drawn;
	atomic_uint skipped;
	FramebufferView shown;
	FramebufferListener* listener;
	void* listener_context;
} Framebuffer;

void framebuffer_init(Framebuffer* framebuffer, uint32_t* canvas,
					  size_t stride);
void framebuffer_listen(Framebuffer* framebuffer, FramebufferListener* listener,
						void* context);
bool framebuffer_draw_begin(Framebuffer* framebuffer);
void framebuffer_draw_end(Framebuffer* framebuffer, int x, int y, int width,
						  int height);
bool framebuffer_read_begin(Framebuffer* framebuffer, FramebufferView* view);
void framebuffer_read_end(Framebuffer* framebuffer);
