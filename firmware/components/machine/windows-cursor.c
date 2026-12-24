#include "windows-internal.h"

static void copy(Call* call, const Surface* target, Rect box,
				 const Surface* source, int x, int y) {
	const Source cells = {
		.read = windows_plain_row, .surface = *source, .x = x, .y = y};
	const Drawing job = {
		.target = target, .source = &cells, .rop = ROP_SRCCOPY};
	const int status = call->status;
	call->status = STATUS_DONE;
	windows_draw(call, &job, &box, 1);
	call->status = status;
}

static Surface saved(const Surface* screen, uint16_t* cells, size_t stride) {
	Surface surface = *screen;
	surface.origin = cells;
	surface.across = 1;
	surface.down = (ptrdiff_t)stride;
	return surface;
}

static bool meet(Rect one, Rect other) { return windows_clip(&one, other); }

static void cursor_hide(Call* call) {
	Cursor* cursor = &call->windows->cursor;
	if (cursor->drawn) {
		const Surface screen = windows_screen(call);
		const Surface under = saved(&screen, cursor->under, CURSOR_SIZE);
		copy(call, &screen, cursor->box, &under, cursor->hot_x - cursor->x,
			 cursor->hot_y - cursor->y);
		cursor->drawn = false;
	}
}

static void cursor_row(Call* call, const Source* source, int x, int y,
					   int count, Pixel* pixels) {
	const Cursor* cursor = source->with;
	const uint8_t* keep = cursor->keep + y * CURSOR_SIZE / 8;
	const uint8_t* flip = cursor->flip + y * CURSOR_SIZE / 8;
	windows_read_pixels(call, &source->surface, x, y, count, pixels);
	for (int i = 0; i < count; i++) {
		const int bit = x + i;
		const int mask = 0x80 >> (bit & 7);
		pixels[i] = (keep[bit >> 3] & mask ? pixels[i] : 0) ^
					(flip[bit >> 3] & mask ? ALL : 0);
	}
}

void windows_cursor_show(Call* call) {
	Cursor* cursor = &call->windows->cursor;
	if (cursor->drawn || !cursor->set || !call->windows->shown) {
		return;
	}
	const Surface screen = windows_screen(call);
	const int left = cursor->x - cursor->hot_x;
	const int top = cursor->y - cursor->hot_y;
	const Source source = {
		.read = cursor_row,
		.surface = saved(&screen, cursor->under, CURSOR_SIZE),
		.x = -left,
		.y = -top,
		.with = cursor};
	const Drawing job = {
		.target = &screen, .source = &source, .rop = ROP_SRCCOPY};
	cursor->box = (Rect){left, top, left + cursor->width, top + cursor->height};
	if (windows_clip(&cursor->box, surface_rect(&screen))) {
		copy(call, &source.surface, shifted(cursor->box, -left, -top), &screen,
			 left, top);
		windows_draw(call, &job, &cursor->box, 1);
		cursor->drawn = true;
	}
}

static void bar_hide(Call* call) {
	WindowsDisplay* windows = call->windows;
	if (windows->bar_drawn) {
		const Framebuffer* framebuffer = call->machine->video.framebuffer;
		const Surface screen = windows_screen(call);
		const Surface under =
			saved(&screen, framebuffer->canvas, framebuffer->stride);
		cursor_hide(call);
		copy(call, &screen, windows->bar, &under, -windows->bar.left,
			 -windows->bar.top);
		windows->bar_drawn = false;
	}
}

static void bar_show(Call* call) {
	WindowsDisplay* windows = call->windows;
	const MachineVideo* video = &call->machine->video;
	const Framebuffer* framebuffer = video->framebuffer;
	if (windows->bar_drawn || !windows->bar_wanted) {
		return;
	}
	const FramebufferRect place =
		framebuffer->overlay(windows->bar_shape, false);
	const Surface screen = windows_screen(call);
	const Surface under =
		saved(&screen, framebuffer->canvas, framebuffer->stride);
	const Rect box = {(int)place.x, (int)place.y, (int)(place.x + place.width),
					  (int)(place.y + place.height)};
	Rect inside = box;
	if (place.width == 0 || place.width > framebuffer->stride ||
		(int)place.height > video->height ||
		!windows_clip(&inside, surface_rect(&screen)) ||
		memcmp(&inside, &box, sizeof(box)) != 0) {
		windows->bar_wanted = false;
		return;
	}
	cursor_hide(call);
	copy(call, &under, shifted(box, -box.left, -box.top), &screen, box.left,
		 box.top);
	(void)framebuffer->overlay(windows->bar_shape, true);
	windows_mark(windows, box);
	windows->bar = box;
	windows->bar_drawn = true;
}

void windows_bar_sync(Call* call) {
	WindowsDisplay* windows = call->windows;
	const Framebuffer* framebuffer = call->machine->video.framebuffer;
	if (!windows->shown || !windows->panel || framebuffer->overlay == NULL) {
		return;
	}
	const unsigned int changes = atomic_load(&framebuffer->overlay_changes);
	if (changes != windows->bar_seen) {
		windows->bar_seen = changes;
		bar_hide(call);
		windows->bar_shape = atomic_load(&framebuffer->overlay_shape);
		windows->bar_wanted =
			framebuffer->overlay(windows->bar_shape, false).width != 0;
	}
	bar_show(call);
}

void windows_exclude_cursor(Call* call, const Surface* surface, Rect box) {
	const WindowsDisplay* windows = call->windows;
	if (!surface->screen) {
		return;
	}
	if (windows->cursor.drawn && meet(box, windows->cursor.box)) {
		cursor_hide(call);
	}
	if (windows->bar_drawn && meet(box, windows->bar)) {
		bar_hide(call);
	}
}

uint32_t windows_set_cursor(Call* call) {
	Cursor* cursor = &call->windows->cursor;
	const Far shape = windows_arg_far(call, 4);
	uint16_t header[6];
	uint8_t masks[2 * CURSOR_SIZE * CURSOR_SIZE / 8];
	if (far_is_null(shape)) {
		cursor_hide(call);
		cursor->set = false;
		return 0;
	}
	if (!windows_far_read(call, shape, header, sizeof(header))) {
		return 0;
	}
	const unsigned int width = header[2];
	const unsigned int height = header[3];
	const unsigned int stride = header[4];
	if (width > CURSOR_SIZE || height > CURSOR_SIZE ||
		stride > CURSOR_SIZE / 8 ||
		!windows_far_read(call, far_add(shape, sizeof(header)), masks,
						  2 * stride * height)) {
		return 0;
	}
	cursor_hide(call);
	memset(cursor->keep, 0xFF, sizeof(cursor->keep));
	memset(cursor->flip, 0, sizeof(cursor->flip));
	for (unsigned int y = 0; y < height; y++) {
		memcpy(cursor->keep + y * CURSOR_SIZE / 8, masks + y * stride, stride);
		memcpy(cursor->flip + y * CURSOR_SIZE / 8,
			   masks + (height + y) * stride, stride);
	}
	cursor->hot_x = (int16_t)header[0];
	cursor->hot_y = (int16_t)header[1];
	cursor->width = (int)width;
	cursor->height = (int)height;
	cursor->set = true;
	return 0;
}

uint32_t windows_move_cursor(Call* call) {
	cursor_hide(call);
	call->windows->cursor.x = windows_arg_int(call, 6);
	call->windows->cursor.y = windows_arg_int(call, 4);
	return 0;
}
