#include "display.h"

#include <string.h>

uint16_t display_rgb565(uint32_t pixel) {
	return (uint16_t)(((pixel >> 8) & 0xf800) | ((pixel >> 5) & 0x07e0) |
					  ((pixel >> 3) & 0x001f));
}

bool display_place(DisplaySize picture, DisplaySize output,
				   DisplayRotation rotation, DisplayPlacement* placement) {
	if (!placement || !picture.width || !picture.height || !output.width ||
		!output.height ||
		(rotation != DISPLAY_ROTATION_0 && rotation != DISPLAY_ROTATION_90 &&
		 rotation != DISPLAY_ROTATION_270)) {
		return false;
	}
	unsigned int width =
		rotation == DISPLAY_ROTATION_0 ? picture.width : picture.height;
	unsigned int height =
		rotation == DISPLAY_ROTATION_0 ? picture.height : picture.width;
	unsigned int scale = picture.width <= 640 && picture.height <= 480 ? 2 : 1;
	if (picture.width <= 720 && picture.height <= 480 &&
		width <= output.width / 2 && height <= output.height / 2) {
		scale = 2;
	}
	if (width > output.width / scale || height > output.height / scale) {
		scale = 1;
	}
	if (width > output.width || height > output.height) {
		return false;
	}
	unsigned int sixteenths = scale * 16U;
	if (scale == 1 && picture.width <= 720 && picture.height <= 480) {
		const unsigned int across = output.width * 16U / width;
		const unsigned int down = output.height * 16U / height;
		const unsigned int fit = across < down ? across : down;
		sixteenths = fit < 32U ? fit : 32U;
	}
	width = width * sixteenths / 16U;
	height = height * sixteenths / 16U;
	unsigned int x = (output.width - width) / 2;
	unsigned int y = (output.height - height) / 2;
	*placement = (DisplayPlacement){.picture = picture,
									.output = output,
									.rotation = rotation,
									.scale = scale,
									.sixteenths = sixteenths,
									.x = x,
									.y = y,
									.width = width,
									.height = height,
									.left = x,
									.right = output.width - width - x,
									.top = y,
									.bottom = output.height - height - y};
	return true;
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
		placement->scale != expected.scale ||
		placement->sixteenths != expected.sixteenths ||
		placement->x != expected.x || placement->y != expected.y ||
		placement->width != expected.width ||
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
						 const uint32_t* source, size_t source_stride,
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
			const unsigned int pu = u * 16U / placement->sixteenths;
			const unsigned int pv = v * 16U / placement->sixteenths;
			unsigned int x = pu;
			unsigned int y = pv;
			if (placement->rotation == DISPLAY_ROTATION_90) {
				x = pv;
				y = placement->picture.height - 1 - pu;
			} else if (placement->rotation == DISPLAY_ROTATION_270) {
				x = placement->picture.width - 1 - pv;
				y = pu;
			}
			destination[(placement->y + v) * destination_stride + placement->x +
						u] = display_rgb565(source[y * source_stride + x]);
		}
	}
	return true;
}

DisplayStep display_step(const PictureView* view, uint32_t shown,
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

const char* display_path(DisplayStep step, const DisplayPlacement* placement) {
	if (step == DISPLAY_KEEP) {
		return "kept";
	}
	if (step == DISPLAY_BLACK) {
		return "black";
	}
	(void)placement;
	return "PPA";
}
