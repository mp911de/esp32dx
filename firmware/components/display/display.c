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
		const unsigned int most = low ? 32U : 16U;
		scale_x = scale_x < most ? scale_x : most;
		scale_y = scale_x;
	}
	const unsigned int shown_width = picture.width * scale_x / 16U;
	const unsigned int shown_height = picture.height * scale_y / 16U;
	const unsigned int width = turned ? shown_height : shown_width;
	const unsigned int height = turned ? shown_width : shown_height;
	*placement = (DisplayPlacement){.picture = picture,
									.output = output,
									.rotation = rotation,
									.scale_x = scale_x,
									.scale_y = scale_y,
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

size_t display_parts(const DisplayPlacement* placement, const DisplayRect* bar,
					 bool under, DisplayPart parts[DISPLAY_PARTS]) {
	const DisplaySize picture = placement->picture;
	const DisplaySize screen = placement->output;
	const bool turned = placement->rotation != DISPLAY_ROTATION_0;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const unsigned int across = turned ? placement->height : placement->width;
	const unsigned int down = turned ? placement->width : placement->height;
	Cut columns = {0};
	Cut rows = {0};
	if (bar != NULL) {
		const unsigned int left =
			!turned     ? placement->x
			: clockwise ? placement->y
						: screen.height - placement->y - placement->height;
		const unsigned int top =
			!turned     ? placement->y
			: clockwise ? screen.width - placement->x - placement->width
						: placement->x;
		columns = cut(bar->x, bar->width, left, across, placement->scale_x,
					  picture.width);
		rows = cut(bar->y, bar->height, top, down, placement->scale_y,
				   picture.height);
	}
	if (columns.from == columns.to || rows.from == rows.to) {
		columns = (Cut){0};
		rows = (Cut){0};
	}
	const unsigned int middle = rows.to - rows.from;
	const DisplayRect below = {columns.from, rows.from,
							   columns.to - columns.from, middle};
	const DisplayRect around[DISPLAY_PARTS] = {
		{0, 0, picture.width, rows.from},
		{0, rows.from, columns.from, middle},
		{columns.to, rows.from, picture.width - columns.to, middle},
		{0, rows.to, picture.width, picture.height - rows.to}};
	size_t count = 0;
	for (size_t i = 0; i < (under ? 1U : DISPLAY_PARTS); i++) {
		const DisplayRect part = under ? below : around[i];
		if (part.width == 0 || part.height == 0) {
			continue;
		}
		const unsigned int x = part.x * placement->scale_x / 16U;
		const unsigned int y = part.y * placement->scale_y / 16U;
		const unsigned int width = part.width * placement->scale_x / 16U;
		const unsigned int height = part.height * placement->scale_y / 16U;
		parts[count++] = (DisplayPart){
			.picture = part,
			.x = placement->x + (!turned     ? x
								 : clockwise ? down - y - height
											 : y),
			.y = placement->y + (!turned     ? y
								 : clockwise ? x
											 : across - x - width)};
	}
	return count;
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

const char* display_path(DisplayStep step) {
	if (step == DISPLAY_KEEP) {
		return "kept";
	}
	if (step == DISPLAY_BLACK) {
		return "black";
	}
	return "PPA";
}
