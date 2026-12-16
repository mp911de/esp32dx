#include "display.h"

#include <string.h>

uint16_t display_rgb565(uint32_t pixel) {
	return (uint16_t)(((pixel >> 8) & 0xf800) | ((pixel >> 5) & 0x07e0) |
					  ((pixel >> 3) & 0x001f));
}

uint8_t display_backlight_duty(unsigned int level) {
	static const uint8_t duties[DISPLAY_LEVELS] = {
		1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 15, 18, 21, 24, 27, 31};
	const unsigned int last = DISPLAY_LEVELS - 1U;
	const unsigned int index = level == 0 ? 0 : level - 1U;
	return duties[index < last ? index : last];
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
	unsigned int width =
		rotation == DISPLAY_ROTATION_0 ? picture.width : picture.height;
	unsigned int height =
		rotation == DISPLAY_ROTATION_0 ? picture.height : picture.width;
	if (width > output.width || height > output.height) {
		return false;
	}
	unsigned int sixteenths = 16U;
	if (picture.width <= 720 && picture.height <= 480) {
		const unsigned int across =
			output.width >= 2 * width ? 32U : output.width * 16U / width;
		const unsigned int down =
			output.height >= 2 * height ? 32U : output.height * 16U / height;
		sixteenths = across < down ? across : down;
	}
	width = width * sixteenths / 16U;
	height = height * sixteenths / 16U;
	*placement = (DisplayPlacement){.picture = picture,
									.output = output,
									.rotation = rotation,
									.sixteenths = sixteenths,
									.x = (output.width - width) / 2,
									.y = (output.height - height) / 2,
									.width = width,
									.height = height};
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
