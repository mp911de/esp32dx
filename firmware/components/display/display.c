#include "display.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

uint8_t display_backlight_percent(unsigned int level) {
	static const uint8_t percents[DISPLAY_LEVELS] = {
		3, 6, 10, 13, 16, 19, 23, 26, 32, 39, 48, 58, 68, 77, 87, 100};
	const unsigned int last = DISPLAY_LEVELS - 1U;
	const unsigned int index = level == 0 ? 0 : level - 1U;
	return percents[index < last ? index : last];
}

size_t display_pixel(DisplaySize output, DisplayRotation rotation,
					 unsigned int x, unsigned int y) {
	if (rotation == DISPLAY_ROTATION_90) {
		return (size_t)x * output.width + (output.width - 1U - y);
	}
	if (rotation == DISPLAY_ROTATION_270) {
		return (size_t)(output.height - 1U - x) * output.width + y;
	}
	return (size_t)y * output.width + x;
}

bool display_place(DisplaySize picture, DisplaySize output,
				   DisplayRotation rotation, DisplayPlacement* placement) {
	if (!placement || !picture.width || !picture.height || !output.width ||
		!output.height ||
		(rotation != DISPLAY_ROTATION_0 && rotation != DISPLAY_ROTATION_90 &&
		 rotation != DISPLAY_ROTATION_270)) {
		return false;
	}
	const bool turned = rotation != DISPLAY_ROTATION_0;
	const unsigned int across = turned ? output.height : output.width;
	const unsigned int down = turned ? output.width : output.height;
	if (picture.width > across || picture.height > down) {
		return false;
	}
	unsigned int scale_x = across * 16U / picture.width;
	unsigned int scale_y = down * 16U / picture.height;
	scale_x = scale_x < scale_y ? scale_x : scale_y;
#if CONFIG_ESP386_DISPLAY_ORIGINAL_SHAPE
	if (turned && picture.width != 720) {
		const unsigned int most = down * 4U / 3U * 16U / picture.width;
		scale_x = scale_x < most ? scale_x : most;
	}
#endif
	if (!turned) {
		const bool low = picture.width <= 720 && picture.height <= 480;
		const bool halved = picture.width <= 360 && picture.height <= 240;
		const unsigned int most = halved ? 64U : low ? 32U : 16U;
		scale_x = scale_x < most ? scale_x : most;
		scale_y = scale_x;
	}
	const bool nns = turned && picture.width == 320 && picture.height == 200;
	const unsigned int nns_x = nns ? scale_x / 16U : 1U;
	const unsigned int nns_y = nns ? scale_y / 16U : 1U;
	scale_x = scale_x / nns_x * nns_x;
	scale_y = scale_y / nns_y * nns_y;
	const unsigned int shown_width = picture.width * scale_x / 16U;
	const unsigned int shown_height = picture.height * scale_y / 16U;
	const unsigned int width = turned ? shown_height : shown_width;
	const unsigned int height = turned ? shown_width : shown_height;
	*placement = (DisplayPlacement){.picture = picture,
									.output = output,
									.rotation = rotation,
									.scale_x = scale_x,
									.scale_y = scale_y,
									.nns_x = nns_x,
									.nns_y = nns_y,
									.x = (output.width - width) / 2,
									.y = (output.height - height) / 2,
									.width = width,
									.height = height};
	return true;
}

static unsigned int along(unsigned int at, unsigned int start,
						  unsigned int length) {
	if (length < 2U) {
		return 0;
	}
	const unsigned int last = length - 1U;
	const unsigned int offset = at > start ? at - start : 0;
	return (offset < last ? offset : last) * UINT16_MAX / last;
}

bool display_point(const DisplayPlacement* placement, unsigned int x,
				   unsigned int y, uint16_t* across, uint16_t* down) {
	const unsigned int u = along(x, placement->x, placement->width);
	const unsigned int v = along(y, placement->y, placement->height);
	const bool turned = placement->rotation != DISPLAY_ROTATION_0;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	*across = (uint16_t)(!turned ? u : clockwise ? v : UINT16_MAX - v);
	*down = (uint16_t)(!turned ? v : clockwise ? UINT16_MAX - u : u);
	return x >= placement->x && x < placement->x + placement->width &&
		   y >= placement->y && y < placement->y + placement->height;
}

typedef struct {
	unsigned int from;
	unsigned int to;
} Cut;

static Cut cut(unsigned int start, unsigned int length, unsigned int margin,
			   unsigned int shown, unsigned int scale, unsigned int size) {
	unsigned int step = 16;
	while (step > 1 && scale * (step / 2) % 16U == 0) {
		step /= 2;
	}
	const unsigned int end = start + length;
	unsigned int from = start > margin ? start - margin : 0;
	unsigned int to = end > margin ? end - margin : 0;
	from = from < shown ? from : shown;
	to = to < shown ? to : shown;
	if (from >= to) {
		return (Cut){0};
	}
	from = from * 16U / scale / step * step;
	to = ((to * 16U + scale - 1U) / scale + step - 1U) / step * step;
	return (Cut){from, to < size ? to : size};
}

bool display_part(const DisplayPlacement* placement,
				  const DisplayRect* uncovered, DisplayPart* part) {
	const DisplaySize picture = placement->picture;
	const DisplaySize screen = placement->output;
	const bool turned = placement->rotation != DISPLAY_ROTATION_0;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const unsigned int across = turned ? placement->height : placement->width;
	const unsigned int down = turned ? placement->width : placement->height;
	DisplayRect area = {0, 0, picture.width, picture.height};
	if (uncovered != NULL) {
		const unsigned int left =
			!turned     ? placement->x
			: clockwise ? placement->y
						: screen.height - placement->y - placement->height;
		const unsigned int top =
			!turned     ? placement->y
			: clockwise ? screen.width - placement->x - placement->width
						: placement->x;
		const Cut columns = cut(uncovered->x, uncovered->width, left, across,
								placement->scale_x, picture.width);
		const Cut rows = cut(uncovered->y, uncovered->height, top, down,
							 placement->scale_y, picture.height);
		area = (DisplayRect){columns.from, rows.from, columns.to - columns.from,
							 rows.to - rows.from};
	}
	if (area.width == 0 || area.height == 0) {
		return false;
	}
	const unsigned int x = area.x * placement->scale_x / 16U;
	const unsigned int y = area.y * placement->scale_y / 16U;
	const unsigned int width = area.width * placement->scale_x / 16U;
	const unsigned int height = area.height * placement->scale_y / 16U;
	*part =
		(DisplayPart){.picture = area,
					  .x = placement->x + (!turned     ? x
										   : clockwise ? down - y - height
													   : y),
					  .y = placement->y + (!turned     ? y
										   : clockwise ? x
													   : across - x - width)};
	return true;
}

static bool half_steps(const DisplayPlacement* placement) {
	return placement->picture.width == 640 &&
		   placement->picture.height == 480 && placement->scale_x == 40 &&
		   placement->scale_y == 40;
}

bool display_keeps_edges(const FramebufferView* view,
						 const DisplayPlacement* placement) {
	const bool whole = placement->scale_x == placement->nns_x * 16U &&
					   placement->scale_y == placement->nns_y * 16U &&
					   placement->nns_x * placement->nns_y > 1U;
	return whole || (view->vga_graphics && half_steps(placement));
}

static uint16_t blend(uint16_t a, uint16_t b) {
	return (uint16_t)((a & b) + (((a ^ b) & 0xf7deU) >> 1));
}

static void enlarge_half(const DisplayPlacement* placement,
						 const DisplayPart* part, const uint16_t* picture,
						 size_t stride, uint16_t* frame) {
	enum { ROWS = 16, WIDE = ROWS / 2 * 5 };
	const DisplayRect area = part->picture;
	const size_t line = placement->output.width;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const ptrdiff_t next = clockwise ? -(ptrdiff_t)stride : (ptrdiff_t)stride;
	for (unsigned int top = 0; top < area.height; top += ROWS) {
		const unsigned int left = area.height - top;
		const unsigned int rows = left < ROWS ? left : ROWS;
		const unsigned int column = clockwise ? left - rows : top;
		const unsigned int first = clockwise ? top + rows - 1U : top;
		const uint16_t* tile = picture + (area.y + first) * stride + area.x;
		const size_t wide = rows / 2U * 5U;
		for (unsigned int x = 0; x < area.width; x += 2) {
			uint16_t lines[3][WIDE];
			for (unsigned int side = 0; side < 2; side++) {
				const uint16_t* from =
					tile + x + (clockwise ? side : 1U - side);
				uint16_t* to = lines[side * 2U];
				for (unsigned int y = 0; y < rows; y += 2) {
					const uint16_t a = from[0];
					const uint16_t b = from[next];
					to[0] = to[1] = a;
					to[2] = blend(a, b);
					to[3] = to[4] = b;
					to += 5;
					from += 2 * next;
				}
			}
			for (size_t i = 0; i < wide; i++) {
				lines[1][i] = blend(lines[0][i], lines[2][i]);
			}
			const unsigned int pair = clockwise ? x : area.width - 2U - x;
			uint16_t* to = frame + (part->y + (size_t)pair / 2U * 5U) * line +
						   part->x + (size_t)column / 2U * 5U;
			static const uint8_t order[] = {0, 0, 1, 2, 2};
			for (unsigned int i = 0; i < 5; i++) {
				memcpy(to + i * line, lines[order[i]], wide * sizeof(*to));
			}
		}
	}
}

void display_enlarge(const DisplayPlacement* placement, const DisplayPart* part,
					 const uint16_t* picture, size_t stride, uint16_t* frame) {
	if (half_steps(placement)) {
		enlarge_half(placement, part, picture, stride, frame);
		return;
	}
	enum { TILE_ROWS = 16 };
	const DisplayRect area = part->picture;
	const size_t line = placement->output.width;
	const unsigned int across = placement->scale_x / 16U;
	const unsigned int down = placement->scale_y / 16U;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const ptrdiff_t next = clockwise ? -(ptrdiff_t)stride : (ptrdiff_t)stride;
	for (unsigned int top = 0; top < area.height; top += TILE_ROWS) {
		const unsigned int left = area.height - top;
		const unsigned int rows = left < TILE_ROWS ? left : TILE_ROWS;
		const unsigned int column = clockwise ? left - rows : top;
		const unsigned int first = clockwise ? top + rows - 1U : top;
		const uint16_t* tile = picture + (area.y + first) * stride + area.x;
		for (unsigned int x = 0; x < area.width; x++) {
			const unsigned int row = clockwise ? x : area.width - 1U - x;
			uint16_t* built = frame + (part->y + (size_t)row * across) * line +
							  part->x + (size_t)column * down;
			const uint16_t* from = tile + x;
			uint16_t* to = built;
			for (unsigned int y = 0; y < rows; y++) {
				for (unsigned int i = 0; i < down; i++) {
					*to++ = *from;
				}
				from += next;
			}
			for (unsigned int i = 1; i < across; i++) {
				memcpy(built + i * line, built,
					   (size_t)rows * down * sizeof(*built));
			}
		}
	}
}

bool display_clear_bars_rgb565(const DisplayPlacement* placement,
							   uint16_t* destination,
							   size_t destination_stride) {
	if (!placement || !destination ||
		destination_stride < placement->output.width ||
		!placement->output.height ||
		destination_stride >
			SIZE_MAX / sizeof(*destination) / placement->output.height) {
		return false;
	}
	DisplayPlacement expected;
	if (!display_place(placement->picture, placement->output,
					   placement->rotation, &expected) ||
		placement->scale_x != expected.scale_x ||
		placement->scale_y != expected.scale_y || placement->x != expected.x ||
		placement->y != expected.y || placement->width != expected.width ||
		placement->height != expected.height) {
		return false;
	}
	for (unsigned int y = 0; y < placement->output.height; y++) {
		uint16_t* row = destination + y * destination_stride;
		if (y < placement->y || y >= placement->y + placement->height) {
			memset(row, 0, placement->output.width * sizeof(*destination));
		} else {
			memset(row, 0, placement->x * sizeof(*destination));
			memset(row + placement->x + placement->width, 0,
				   (placement->output.width - placement->x - placement->width) *
					   sizeof(*destination));
		}
	}
	return true;
}

bool display_blit_rgb565(const DisplayPlacement* placement,
						 const uint16_t* source, size_t source_stride,
						 uint16_t* destination, size_t destination_stride) {
	if (!placement || !source || !placement->picture.height ||
		source_stride < placement->picture.width ||
		source_stride >
			SIZE_MAX / sizeof(*source) / placement->picture.height ||
		!display_clear_bars_rgb565(placement, destination,
								   destination_stride)) {
		return false;
	}
	for (unsigned int v = 0; v < placement->height; v++) {
		for (unsigned int u = 0; u < placement->width; u++) {
			const bool turned = placement->rotation != DISPLAY_ROTATION_0;
			unsigned int x = (turned ? v : u) * 16U / placement->scale_x;
			unsigned int y = (turned ? u : v) * 16U / placement->scale_y;
			if (placement->rotation == DISPLAY_ROTATION_90) {
				y = placement->picture.height - 1 - y;
			} else if (placement->rotation == DISPLAY_ROTATION_270) {
				x = placement->picture.width - 1 - x;
			}
			destination[(placement->y + v) * destination_stride + placement->x +
						u] = source[y * source_stride + x];
		}
	}
	return true;
}

DisplayStep display_step(const FramebufferView* view, uint32_t shown,
						 DisplaySize output, DisplayRotation rotation,
						 DisplayPlacement* placement) {
	if (view->number == shown) {
		return DISPLAY_KEEP;
	}
	return view->pixels != NULL &&
				   display_place((DisplaySize){view->width, view->height},
								 output, rotation, placement)
			   ? DISPLAY_RENDER
			   : DISPLAY_BLACK;
}

const char* display_path(DisplayStep step, const FramebufferView* view,
						 const DisplayPlacement* placement) {
	if (step == DISPLAY_KEEP) {
		return "kept";
	}
	if (step == DISPLAY_BLACK) {
		return "black";
	}
	return display_keeps_edges(view, placement) ? "CPU" : "PPA";
}
