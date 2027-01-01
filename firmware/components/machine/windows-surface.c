#include "windows-internal.h"

enum { ROW_BYTES = CHUNK * 3 };

bool windows_clip(Rect* box, Rect limit) {
	box->left = box->left < limit.left ? limit.left : box->left;
	box->top = box->top < limit.top ? limit.top : box->top;
	box->right = box->right > limit.right ? limit.right : box->right;
	box->bottom = box->bottom > limit.bottom ? limit.bottom : box->bottom;
	return box->left < box->right && box->top < box->bottom;
}

bool windows_clip_to(Call* call, Rect* box, Far rectangle) {
	int16_t edges[4];
	if (far_is_null(rectangle)) {
		return box->left < box->right && box->top < box->bottom;
	}
	windows_far_read(call, rectangle, edges, sizeof(edges));
	return windows_clip(box, (Rect){edges[0], edges[1], edges[2], edges[3]});
}

Surface windows_screen(const Call* call) {
	const WindowsDisplay* windows = call->windows;
	Surface surface = {.format = windows->depth->cell, .screen = true};
	if (windows->shown) {
		surface.width = windows->width;
		surface.height = windows->height;
		surface.origin = windows->cells;
		surface.across = windows->across;
		surface.down = windows->down;
	}
	return surface;
}

bool windows_pdevice(Call* call, Far device, Surface* surface) {
	uint8_t bytes[DEVICE_BYTES];
	if (far_is_null(device) ||
		!windows_far_read(call, device, bytes, sizeof(bytes))) {
		if (call->status == STATUS_DONE) {
			call->status = STATUS_LOST;
		}
		return false;
	}
	if (get_word(bytes) != 0) {
		*surface = windows_screen(call);
		return true;
	}
	const Format* bitmap = call->windows->depth->bitmap;
	const bool mono = bytes[8] == 1 && bytes[9] == 1;
	if (!mono && (bytes[8] != 1 || bytes[9] != bitmap->bits)) {
		call->status = STATUS_LOST;
		return false;
	}
	*surface = (Surface){.format = mono ? &WINDOWS_BITS : bitmap,
						 .mono = mono,
						 .width = get_word(bytes + 2),
						 .height = get_word(bytes + 4),
						 .pitch = get_word(bytes + 6),
						 .across = 1,
						 .bits = far_pointer(bytes + 10),
						 .step = get_word(bytes + 22),
						 .scans = get_word(bytes + 24)};
	return true;
}

typedef struct {
	Far far;
	uint32_t size;
	int skew;
} Span;

static Span span_of(const Surface* surface, int x, int y, int count) {
	const int bits = surface->format->bits;
	const int first = x * bits >> 3;
	const int last = ((x + count) * bits - 1) >> 3;
	Far far = surface->bits;
	if (surface->scans != 0) {
		far.selector += (uint16_t)(y / surface->scans * surface->step);
		y %= surface->scans;
	}
	return (Span){
		.far = far_add(far, (uint32_t)y * surface->pitch + (uint32_t)first),
		.size = (uint32_t)(last - first + 1),
		.skew = bits < 8 ? x - (first << 3) / bits : 0};
}

bool windows_probe_bits(Call* call, const Surface* surface, Rect box,
						bool write) {
	for (int y = box.top; !surface->screen && y < box.bottom; y++) {
		const Span span = span_of(surface, box.left, y, box.right - box.left);
		if (!windows_far_probe(call, span.far, span.size, write)) {
			return false;
		}
	}
	return call->status == STATUS_DONE;
}

void windows_read_cells(Call* call, const Surface* surface, int x, int y,
						int count, void* cells) {
	const Span span = span_of(surface, x, y, count);
	windows_far_read(call, span.far, cells, span.size);
}

void windows_read_pixels(Call* call, const Surface* surface, int x, int y,
						 int count, Pixel* pixels) {
	const Format* format = surface->format;
	if (surface->origin != NULL) {
		const int skew = format->bits < 8 ? x : 0;
		format->read(cells_at(surface, x - skew, y), skew, surface->across,
					 count, pixels);
		return;
	}
	alignas(Pixel) uint8_t bytes[ROW_BYTES];
	const Span span = span_of(surface, x, y, count);
	windows_far_read(call, span.far, bytes, span.size);
	format->read(bytes, span.skew, 1, count, pixels);
}

void windows_write_pixels(Call* call, const Surface* surface, int x, int y,
						  int count, const Pixel* pixels) {
	const Format* format = surface->format;
	if (surface->origin != NULL) {
		const int skew = format->bits < 8 ? x : 0;
		format->write(cells_at(surface, x - skew, y), skew, surface->across,
					  count, pixels);
		return;
	}
	alignas(Pixel) uint8_t bytes[ROW_BYTES];
	const Span span = span_of(surface, x, y, count);
	if (format->bits < 8) {
		windows_far_read(call, span.far, bytes, span.size);
	}
	format->write(bytes, span.skew, 1, count, pixels);
	windows_far_write(call, span.far, bytes, span.size);
}

static void spread(const Surface* target, void* to, const Surface* source,
				   const void* from, int count) {
	if (target->format->bits == 8) {
		for (int i = 0; i < count; i++) {
			((uint8_t*)to)[i * target->across] =
				((const uint8_t*)from)[i * source->across];
		}
		return;
	}
	for (int i = 0; i < count; i++) {
		((uint16_t*)to)[i * target->across] =
			((const uint16_t*)from)[i * source->across];
	}
}

void windows_copy(Call* call, const Surface* target, int x, int y,
				  const Surface* source, int source_x, int source_y,
				  int count) {
	const uint32_t size = (uint32_t)(count * target->format->bits / 8);
	if (target->origin != NULL && source->origin != NULL) {
		spread(target, cells_at(target, x, y), source,
			   cells_at(source, source_x, source_y), count);
	} else if (target->origin != NULL) {
		windows_far_read(call, span_of(source, source_x, source_y, count).far,
						 cells_at(target, x, y), size);
	} else if (source->origin != NULL) {
		windows_far_write(call, span_of(target, x, y, count).far,
						  cells_at(source, source_x, source_y), size);
	} else {
		uint8_t bytes[ROW_BYTES];
		windows_far_read(call, span_of(source, source_x, source_y, count).far,
						 bytes, size);
		windows_far_write(call, span_of(target, x, y, count).far, bytes, size);
	}
}
