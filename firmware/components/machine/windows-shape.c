#include "windows-internal.h"

typedef struct {
	Call* call;
	Drawing job;
	Rect limit;
	int count;
	Rect boxes[12];
} Pieces;

static void flush(Pieces* pieces) {
	windows_draw(pieces->call, &pieces->job, pieces->boxes, pieces->count);
	pieces->count = 0;
}

static void add(Pieces* pieces, Rect box) {
	if (!windows_clip(&box, pieces->limit)) {
		return;
	}
	if (pieces->count == sizeof(pieces->boxes) / sizeof(*pieces->boxes)) {
		flush(pieces);
	}
	pieces->boxes[pieces->count++] = box;
}

static bool grown(Rect* box, int x, int y) {
	if (y == box->top && box->bottom == y + 1) {
		if (x == box->right) {
			box->right++;
			return true;
		}
		if (x == box->left - 1) {
			box->left--;
			return true;
		}
	}
	if (x == box->left && box->right == x + 1) {
		if (y == box->bottom) {
			box->bottom++;
			return true;
		}
		if (y == box->top - 1) {
			box->top--;
			return true;
		}
	}
	return false;
}

static void plot(Pieces* pieces, int x, int y) {
	const Rect limit = pieces->limit;
	if (x >= limit.left && x < limit.right && y >= limit.top &&
		y < limit.bottom &&
		(pieces->count == 0 ||
		 !grown(&pieces->boxes[pieces->count - 1], x, y))) {
		add(pieces, (Rect){x, y, x + 1, y + 1});
	}
}

static unsigned int lifted(unsigned int rop2) {
	const unsigned int table = (rop2 - 1) & 15;
	return (table & 3) * 0x05 | (table >> 2) * 0x50;
}

uint32_t windows_bit_blt(Call* call) {
	const unsigned int rop = windows_arg_dword(call, 12) >> 16 & 0xFF;
	const bool from = uses_source(rop);
	const int x = windows_arg_int(call, 30);
	const int y = windows_arg_int(call, 28);
	const int across = windows_arg_int(call, 22) - x;
	const int down = windows_arg_int(call, 20) - y;
	Rect box = {x, y, x + windows_arg_word(call, 18),
				y + windows_arg_word(call, 16)};
	Surface target;
	Surface bitmap = {0};
	Source source = {0};
	PhysicalBrush brush;
	DrawMode mode;
	if (!windows_pdevice(call, windows_arg_far(call, 32), &target) ||
		(from && !windows_pdevice(call, windows_arg_far(call, 24), &bitmap))) {
		return 0;
	}
	windows_load_brush(call, windows_arg_far(call, 8), &brush);
	windows_load_mode(call, windows_arg_far(call, 4), &mode);
	if (uses_pattern(rop) && brush.style == BRUSH_HOLLOW) {
		return 0;
	}
	if (!windows_clip(&box, surface_rect(&target)) ||
		(from &&
		 !windows_clip(&box, shifted(surface_rect(&bitmap), -across, -down)))) {
		return 1;
	}
	const Rect reads = shifted(box, across, down);
	if (!windows_probe_bits(call, &target, box, true) ||
		(from && !windows_probe_bits(call, &bitmap, reads, false))) {
		return 0;
	}
	windows_exclude_cursor(call, &target, box);
	if (from) {
		windows_exclude_cursor(call, &bitmap, reads);
		source = windows_source(call->windows, &bitmap, &target, &mode);
		source.x = across;
		source.y = down;
	}
	const Drawing job = {.target = &target,
						 .source = from ? &source : NULL,
						 .brush = &brush,
						 .mode = &mode,
						 .rop = rop};
	windows_draw(call, &job, &box, 1);
	return 1;
}

uint32_t windows_pixel(Call* call) {
	const int x = windows_arg_int(call, 14);
	const int y = windows_arg_int(call, 12);
	const Far far = windows_arg_far(call, 4);
	const Rect box = {x, y, x + 1, y + 1};
	alignas(Pixel) uint8_t cell[2 * sizeof(Pixel)] = {0};
	Surface target;
	DrawMode mode;
	Pixel pixel = BLACK;
	if (!windows_pdevice(call, windows_arg_far(call, 16), &target) || x < 0 ||
		y < 0 || x >= target.width || y >= target.height ||
		!windows_probe_bits(call, &target, box, !far_is_null(far))) {
		return FAILED;
	}
	windows_exclude_cursor(call, &target, box);
	if (far_is_null(far)) {
		windows_read_pixels(call, &target, x, y, 1, &pixel);
		return target.mono ? PHYSICAL | (pixel & 0xFF)
						   : pixel | call->windows->depth->tag;
	}
	windows_load_mode(call, far, &mode);
	const int column = x & 1;
	Source source = {
		.read = windows_plain_row, .surface = target, .x = column - x, .y = -y};
	const Drawing job = {.target = &target,
						 .source = &source,
						 .rop = ((mode.rop2 - 1U) & 15) * 0x11};
	source.surface.origin = cell;
	source.surface.across = 1;
	pixel = windows_surface_color(call->windows, &target,
								  windows_arg_dword(call, 8));
	windows_write_pixels(call, &source.surface, column, 0, 1, &pixel);
	windows_draw(call, &job, &box, 1);
	return 1;
}

uint32_t windows_scan_lr(Call* call) {
	enum { MATCH = 1, LEFTWARD = 2, OUTSIDE = 0x8000, NONE = 0xFFFF };
	const int y = windows_arg_int(call, 10);
	const unsigned int style = windows_arg_word(call, 4);
	const bool leftward = (style & LEFTWARD) != 0;
	int x = windows_arg_int(call, 12);
	Surface target;
	if (!windows_pdevice(call, windows_arg_far(call, 14), &target)) {
		return OUTSIDE;
	}
	const Pixel wanted = windows_surface_color(call->windows, &target,
											   windows_arg_dword(call, 6));
	const Rect line = {0, y, target.width, y + 1};
	if (x < 0 || y < 0 || x >= target.width || y >= target.height ||
		!windows_probe_bits(call, &target, line, false)) {
		return OUTSIDE;
	}
	windows_exclude_cursor(call, &target, line);
	while (x >= 0 && x < target.width) {
		Pixel pixels[CHUNK];
		const int left = leftward ? x + 1 : target.width - x;
		const int count = left < CHUNK ? left : CHUNK;
		const int first = leftward ? x - count + 1 : x;
		windows_read_pixels(call, &target, first, y, count, pixels);
		for (int i = 0; i < count; i++) {
			const int at = leftward ? count - 1 - i : i;
			if ((pixels[at] == wanted) == ((style & MATCH) != 0)) {
				return (uint32_t)(first + at);
			}
		}
		x = leftward ? first - 1 : first + count;
	}
	return NONE;
}

static void mask_row(Call* call, const Source* source, int x, int y, int count,
					 Pixel* pixels) {
	const uint8_t* mask = source->with;
	(void)call;
	for (int i = 0; i < count; i++) {
		pixels[i] = mask[y & 7] & 0x80 >> ((x + i) & 7) ? ALL : BLACK;
	}
}

static void scan_lines(Pieces* pieces, Far points, unsigned int count) {
	Call* call = pieces->call;
	const Drawing* job = &pieces->job;
	const PhysicalBrush* brush = job->brush;
	Source mask = {.read = mask_row};
	int16_t point[2];
	windows_far_read(call, points, point, sizeof(point));
	const int y = point[1];
	Rect line = {pieces->limit.left, y, pieces->limit.right, y + 1};
	if (!windows_clip(&line, pieces->limit) ||
		!windows_probe_bits(call, job->target, line, true)) {
		return;
	}
	windows_exclude_cursor(call, job->target, line);
	if (brush != NULL && brush->style == BRUSH_HATCHED &&
		job->mode->mode == MODE_TRANSPARENT) {
		mask.with = brush->mask;
		pieces->job.source = &mask;
		pieces->job.rop = (job->rop & 0xCC) | 0x22;
	}
	for (unsigned int i = 1; i < count; i++) {
		windows_far_read(call, far_add(points, i * 4), point, sizeof(point));
		add(pieces, (Rect){point[0], y, point[1], y + 1});
	}
	flush(pieces);
	pieces->job.source = NULL;
}

static void poly_line(Pieces* pieces, Far points, unsigned int count,
					  uint8_t dashes) {
	Call* call = pieces->call;
	const DrawMode* mode = pieces->job.mode;
	const Pixel ink = pieces->job.ink;
	const Pixel gap = windows_translated_color(
		call->windows, pieces->job.target, mode->background);
	unsigned int step = 0;
	int16_t point[2];
	Rect bounds = {INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN};
	for (unsigned int i = 0; i < count; i++) {
		windows_far_read(call, far_add(points, i * 4), point, sizeof(point));
		const int x = point[0];
		const int y = point[1];
		bounds.left = x < bounds.left ? x : bounds.left;
		bounds.top = y < bounds.top ? y : bounds.top;
		bounds.right = x >= bounds.right ? x + 1 : bounds.right;
		bounds.bottom = y >= bounds.bottom ? y + 1 : bounds.bottom;
	}
	if (!windows_clip(&bounds, pieces->limit) ||
		!windows_probe_bits(call, pieces->job.target, bounds, true)) {
		return;
	}
	windows_exclude_cursor(call, pieces->job.target, bounds);
	pieces->limit = bounds;
	windows_far_read(call, points, point, sizeof(point));
	int x = point[0];
	int y = point[1];
	for (unsigned int i = 1; i < count; i++) {
		windows_far_read(call, far_add(points, i * 4), point, sizeof(point));
		const int end_x = point[0];
		const int end_y = point[1];
		const int dx = end_x > x ? end_x - x : x - end_x;
		const int dy = end_y > y ? end_y - y : y - end_y;
		const int step_x = end_x > x ? 1 : -1;
		const int step_y = end_y > y ? 1 : -1;
		int error = dx - dy;
		while (x != end_x || y != end_y) {
			const bool lit = dashes >> (7 - (step >> 2 & 7)) & 1;
			if (lit || mode->mode == MODE_OPAQUE) {
				const Pixel color = lit ? ink : gap;
				if (color != pieces->job.ink) {
					flush(pieces);
					pieces->job.ink = color;
				}
				plot(pieces, x, y);
			}
			step++;
			const int twice = 2 * error;
			if (twice > -dy) {
				error -= dy;
				x += step_x;
			}
			if (twice < dx) {
				error += dx;
				y += step_y;
			}
		}
	}
	flush(pieces);
}

uint32_t windows_output(Call* call) {
	enum {
		SCAN_LINES = 4,
		POLY_LINE = 18,
		BEGIN_SCAN = 80,
		END_SCAN = 81,
		SIMULATE = 0xFFFF
	};
	static const uint8_t DASHES[PEN_NONE] = {0xFF, 0xE7, 0xAA, 0xE4, 0xEA};
	const unsigned int style = windows_arg_word(call, 26);
	const unsigned int count = windows_arg_word(call, 24);
	const Far points = windows_arg_far(call, 20);
	const Far pen_far = windows_arg_far(call, 16);
	const Far brush_far = windows_arg_far(call, 12);
	const bool filled = style == SCAN_LINES && !far_is_null(brush_far);
	uint8_t pen[PEN_BYTES] = {PEN_NONE};
	Pixel ink = BLACK;
	Surface target;
	PhysicalBrush brush;
	DrawMode mode;
	if (style == BEGIN_SCAN || style == END_SCAN) {
		return 1;
	}
	if (style != SCAN_LINES && style != POLY_LINE) {
		return SIMULATE;
	}
	if (!windows_pdevice(call, windows_arg_far(call, 28), &target)) {
		return 0;
	}
	if (filled) {
		windows_load_brush(call, brush_far, &brush);
	} else {
		if (!far_is_null(pen_far)) {
			windows_far_read(call, pen_far, pen, sizeof(pen));
		}
		ink = windows_translated_color(call->windows, &target,
									   get_dword(pen + 4));
	}
	windows_load_mode(call, windows_arg_far(call, 8), &mode);
	Pieces pieces;
	pieces.call = call;
	pieces.job = (Drawing){.target = &target,
						   .brush = filled ? &brush : NULL,
						   .ink = ink,
						   .mode = &mode,
						   .rop = lifted(mode.rop2)};
	pieces.limit = surface_rect(&target);
	pieces.count = 0;
	if (count < 2 || !windows_far_probe(call, points, count * 4, false) ||
		(filled ? brush.style == BRUSH_HOLLOW : get_word(pen) >= PEN_NONE)) {
		return 1;
	}
	if (style == SCAN_LINES) {
		scan_lines(&pieces, points, count);
	} else if (windows_clip_to(call, &pieces.limit, windows_arg_far(call, 4))) {
		poly_line(&pieces, points, count, DASHES[get_word(pen)]);
	}
	return 1;
}

uint32_t windows_fast_border(Call* call) {
	const unsigned int rop = windows_arg_dword(call, 20) >> 16 & 0xFF;
	const int across = windows_arg_word(call, 26);
	const int down = windows_arg_word(call, 24);
	int16_t edges[4];
	Surface target;
	PhysicalBrush brush;
	DrawMode mode;
	if (uses_source(rop) ||
		!windows_pdevice(call, windows_arg_far(call, 16), &target) ||
		!windows_far_read(call, windows_arg_far(call, 28), edges,
						  sizeof(edges))) {
		return 0;
	}
	windows_load_brush(call, windows_arg_far(call, 12), &brush);
	windows_load_mode(call, windows_arg_far(call, 8), &mode);
	const Rect frame = {edges[0], edges[1], edges[2], edges[3]};
	const int top = frame.top + down;
	const int bottom = frame.bottom - down;
	const Rect sides[4] = {{frame.left, frame.top, frame.right, top},
						   {frame.left, bottom, frame.right, frame.bottom},
						   {frame.left, top, frame.left + across, bottom},
						   {frame.right - across, top, frame.right, bottom}};
	const Drawing job = {
		.target = &target, .brush = &brush, .mode = &mode, .rop = rop};
	Rect limit = surface_rect(&target);
	Rect all = frame;
	if (!windows_clip_to(call, &limit, windows_arg_far(call, 4)) ||
		!windows_clip(&all, limit)) {
		return 1;
	}
	if (!windows_probe_bits(call, &target, all, true)) {
		return 0;
	}
	windows_exclude_cursor(call, &target, all);
	for (int i = 0; i < 4; i++) {
		Rect side = sides[i];
		if (windows_clip(&side, limit)) {
			windows_draw(call, &job, &side, 1);
		}
	}
	return 1;
}
