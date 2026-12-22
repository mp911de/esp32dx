#include "framebuffer.h"

enum { DRAWING = 1 << 30, PENDING = 1 << 29, READERS = PENDING - 1 };

void framebuffer_init(Framebuffer* framebuffer, uint16_t* canvas,
					  size_t stride) {
	framebuffer->canvas = canvas;
	framebuffer->stride = stride;
	framebuffer->shown = (FramebufferView){.stride = stride};
	atomic_init(&framebuffer->lease, 0);
	atomic_init(&framebuffer->drawn, 0);
	atomic_init(&framebuffer->skipped, 0);
	atomic_init(&framebuffer->interval_us, FRAMEBUFFER_INTERVAL_US);
	framebuffer->listener = NULL;
	framebuffer->listener_context = NULL;
}

void framebuffer_listen(Framebuffer* framebuffer, FramebufferListener* listener,
						void* context) {
	framebuffer->listener_context = context;
	framebuffer->listener = listener;
}

bool framebuffer_draw_begin(Framebuffer* framebuffer) {
	unsigned int lease =
		atomic_load_explicit(&framebuffer->lease, memory_order_relaxed);
	for (;;) {
		if ((lease & DRAWING) != 0) {
			return false;
		}
		const bool read = (lease & READERS) != 0;
		if (atomic_compare_exchange_weak_explicit(
				&framebuffer->lease, &lease, read ? lease | PENDING : DRAWING,
				memory_order_acquire, memory_order_relaxed)) {
			if (read) {
				atomic_fetch_add_explicit(&framebuffer->skipped, 1,
										  memory_order_relaxed);
			}
			return !read;
		}
	}
}

void framebuffer_draw_end(Framebuffer* framebuffer, int x, int y, int width,
						  int height) {
	const bool blank = width <= 0 || height <= 0;
	framebuffer->shown = (FramebufferView){
		.pixels =
			blank ? NULL
				  : framebuffer->canvas + (size_t)y * framebuffer->stride + x,
		.width = blank ? 0U : (unsigned int)width,
		.height = blank ? 0U : (unsigned int)height,
		.stride = framebuffer->stride,
		.number = framebuffer->shown.number + 1};
	atomic_fetch_add_explicit(&framebuffer->drawn, 1, memory_order_relaxed);
	atomic_store_explicit(&framebuffer->lease, 0, memory_order_release);
	if (framebuffer->listener != NULL) {
		framebuffer->listener(framebuffer->listener_context);
	}
}

bool framebuffer_read_begin(Framebuffer* framebuffer, FramebufferView* view) {
	unsigned int lease =
		atomic_load_explicit(&framebuffer->lease, memory_order_relaxed);
	do {
		if (lease & (DRAWING | PENDING)) {
			return false;
		}
	} while (!atomic_compare_exchange_weak_explicit(
		&framebuffer->lease, &lease, lease + 1, memory_order_acquire,
		memory_order_relaxed));
	*view = framebuffer->shown;
	return true;
}

void framebuffer_read_end(Framebuffer* framebuffer) {
	atomic_fetch_sub_explicit(&framebuffer->lease, 1, memory_order_release);
}
