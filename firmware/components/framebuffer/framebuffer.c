#include "framebuffer.h"

enum { DRAWING = 1 << 30, PENDING = 1 << 29, READERS = PENDING - 1 };

uint32_t framebuffer_bands_of(int top, int bottom) {
	uint32_t bands = 0;
	for (int i = 0; i < FRAMEBUFFER_BANDS; i++) {
		if (top < (i + 1) * FRAMEBUFFER_BAND_LINES &&
			bottom > i * FRAMEBUFFER_BAND_LINES) {
			bands |= 1U << i;
		}
	}
	return bands;
}

void framebuffer_init(Framebuffer* framebuffer, uint16_t* canvas,
					  size_t stride) {
	framebuffer->canvas = canvas;
	framebuffer->stride = stride;
	framebuffer->shown = (FramebufferView){.stride = stride};
	atomic_init(&framebuffer->lease, 0);
	atomic_init(&framebuffer->drawn, 0);
	atomic_init(&framebuffer->skipped, 0);
	atomic_init(&framebuffer->interval_us, FRAMEBUFFER_INTERVAL_US);
	framebuffer->panel = (FramebufferPanel){0};
	framebuffer->flush = NULL;
	framebuffer->convert = NULL;
	framebuffer->overlay = NULL;
	atomic_init(&framebuffer->overlay_shape, 0);
	atomic_init(&framebuffer->overlay_changes, 0);
	atomic_init(&framebuffer->panel_asked, false);
	atomic_init(&framebuffer->panel_granted, false);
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

bool framebuffer_drawing(const Framebuffer* framebuffer) {
	return (atomic_load(&framebuffer->lease) & DRAWING) != 0;
}

void framebuffer_draw_end(Framebuffer* framebuffer, int x, int y, int width,
						  int height) {
	framebuffer_draw_end_vga(framebuffer, x, y, width, height, false,
							 UINT32_MAX);
}

void framebuffer_draw_end_vga(Framebuffer* framebuffer, int x, int y, int width,
							  int height, bool graphics, uint32_t bands) {
	const bool blank = width <= 0 || height <= 0;
	const uint32_t number = framebuffer->shown.number + 1;
	for (unsigned int i = 0; i < FRAMEBUFFER_BANDS; i++) {
		if ((bands >> i & 1U) != 0) {
			framebuffer->bands[i] = number;
		}
	}
	framebuffer->shown = (FramebufferView){
		.pixels =
			blank ? NULL
				  : framebuffer->canvas + (size_t)y * framebuffer->stride + x,
		.width = blank ? 0U : (unsigned int)width,
		.height = blank ? 0U : (unsigned int)height,
		.stride = framebuffer->stride,
		.number = number,
		.bands = framebuffer->bands,
		.vga_graphics = graphics};
	if (!blank) {
		framebuffer_panel_release(framebuffer);
	}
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

void framebuffer_panel_ask(Framebuffer* framebuffer) {
	atomic_store(&framebuffer->panel_asked, true);
}

void framebuffer_panel_release(Framebuffer* framebuffer) {
	atomic_store(&framebuffer->panel_asked, false);
}

bool framebuffer_panel_asked(const Framebuffer* framebuffer) {
	return atomic_load(&framebuffer->panel_asked);
}

void framebuffer_panel_grant(Framebuffer* framebuffer, bool granted) {
	atomic_store(&framebuffer->panel_granted, granted);
}

bool framebuffer_panel_granted(const Framebuffer* framebuffer) {
	return atomic_load(&framebuffer->panel_granted);
}
