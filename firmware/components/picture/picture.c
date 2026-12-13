#include "picture.h"

enum { DRAWING = 1 << 30, PENDING = 1 << 29, READERS = PENDING - 1 };

void picture_init(Picture* picture, uint32_t* canvas, size_t stride) {
	picture->canvas = canvas;
	picture->stride = stride;
	picture->shown = (PictureView){.stride = stride};
	atomic_init(&picture->lease, 0);
	atomic_init(&picture->drawn, 0);
	atomic_init(&picture->skipped, 0);
	picture->listener = NULL;
	picture->listener_context = NULL;
}

void picture_listen(Picture* picture, PictureListener* listener,
					void* context) {
	picture->listener_context = context;
	picture->listener = listener;
}

bool picture_draw_begin(Picture* picture) {
	unsigned int lease =
		atomic_load_explicit(&picture->lease, memory_order_relaxed);
	for (;;) {
		const bool read = (lease & READERS) != 0;
		if (atomic_compare_exchange_weak_explicit(
				&picture->lease, &lease, read ? lease | PENDING : DRAWING,
				memory_order_acquire, memory_order_relaxed)) {
			if (read) {
				atomic_fetch_add_explicit(&picture->skipped, 1,
										  memory_order_relaxed);
			}
			return !read;
		}
	}
}

void picture_draw_end(Picture* picture, int x, int y, int width, int height) {
	const bool blank = width <= 0 || height <= 0;
	picture->shown = (PictureView){
		.pixels =
			blank ? NULL : picture->canvas + (size_t)y * picture->stride + x,
		.width = blank ? 0U : (unsigned int)width,
		.height = blank ? 0U : (unsigned int)height,
		.stride = picture->stride,
		.number = picture->shown.number + 1};
	atomic_fetch_add_explicit(&picture->drawn, 1, memory_order_relaxed);
	atomic_store_explicit(&picture->lease, 0, memory_order_release);
	if (picture->listener != NULL) {
		picture->listener(picture->listener_context);
	}
}

bool picture_read_begin(Picture* picture, PictureView* view) {
	unsigned int lease =
		atomic_load_explicit(&picture->lease, memory_order_relaxed);
	do {
		if (lease & (DRAWING | PENDING)) {
			return false;
		}
	} while (!atomic_compare_exchange_weak_explicit(
		&picture->lease, &lease, lease + 1, memory_order_acquire,
		memory_order_relaxed));
	*view = picture->shown;
	return true;
}

void picture_read_end(Picture* picture) {
	atomic_fetch_sub_explicit(&picture->lease, 1, memory_order_release);
}
