#include "controls-overlay.h"

enum {
	WIDTH = 263,
	EJECT_WIDTH = 96,
	HEIGHT = 52,
	MARGIN = 16,
	DESIGN_WIDTH = 640,
	BEVEL = 4,
	ICON_X = 11,
	ICON_Y = 10,
	ICON_SIZE = 16,
	ICON_SCALE = 2,
	BOX_X = 54,
	BOX_Y = 15,
	BOX_HEIGHT = 22,
	BOX_PAD = 3,
	BLOCK_WIDTH = 10,
	BLOCK_HEIGHT = 16,
	BLOCK_PITCH = 12,
	BOX_WIDTH = (CONTROL_BLOCKS * BLOCK_PITCH) + 4,
	BLACK = 0x000000,
	BLUE = 0x0000A8,
	GREY = 0xA8A8A8,
	DARK = 0x545454,
	WHITE = 0xFCFCFC,
	YELLOW = 0xFCFC54,
	RED = 0xA80000,
	CYAN = 0x54FCFC,
	MAGENTA = 0xFC54FC
};

typedef const char Icon[ICON_SIZE][ICON_SIZE + 1];

static Icon sun = {
	".......kk.......", ".......kk.......", "..kk........kk..",
	"..kkk.kkkk.kkk..", "....kkyyyykk....", "....kyyyyyyk....",
	"..kkkkkkkkkkkk..", "kk.kkwkyykwkk.kk", "kk.kkkkyykkkk.kk",
	"...kyyyyyyyyk...", "....kykkkkyk....", "....kkyyyykk....",
	"..kkk.kkkk.kkk..", "..kk........kk..", ".......kk.......",
	".......kk.......",
};

static Icon speaker = {
	"................", ".......kk.......", "......kgk...k...",
	".....kggk....k..", "....kgggk.k..k..", "kkkkggggk..k..k.",
	"kgdkggggk..k..k.", "kgdkggggk..k..k.", "kgdkggggk..k..k.",
	"kgdkggggk..k..k.", "kkkkggggk..k..k.", "....kgggk.k..k..",
	".....kggk....k..", "......kgk...k...", ".......kk.......",
	"................",
};

static Icon muted_speaker = {
	"................", ".......kk.......", "......kgk.......",
	".....kggk.......", "....kgggk.......", "kkkkggggk.r....r",
	"kgdkggggk..r..r.", "kgdkggggk...rr..", "kgdkggggk...rr..",
	"kgdkggggk..r..r.", "kkkkggggk.r....r", "....kgggk.......",
	".....kggk.......", "......kgk.......", ".......kk.......",
	"................",
};

static Icon disc = {
	".kkkkkkkkkkkkkk.", "kwwwwwwwwwwwwwwk", "kgggggggggggyggk",
	"kggggggggggggggk", "kgkkkkkkkkkkkkgk", "kdkwwgkkkkpygkdk",
	".kkwgkwwwwkygkk.", "..kggkw..wkggk..", "..kpykwwwwkggk..",
	"..kpcckkkkgwgk..", "k..kccgggwwdk..k", ".k.kkgggwwdkk.k.",
	".....kkddkk.....", "...k...kk...k...", "..k..........k..",
	".......kk.......",
};

static Icon eject = {
	"................", "................", ".......bb.......",
	"......bbbb......", ".....bbbbbb.....", "....bbbbbbbb....",
	"...bbbbbbbbbb...", "..bbbbbbbbbbbb..", ".bbbbbbbbbbbbbb.",
	"................", "................", ".bbbbbbbbbbbbbb.",
	".bbbbbbbbbbbbbb.", ".bbbbbbbbbbbbbb.", "................",
	"................",
};

static uint32_t icon_colour(char code) {
	switch (code) {
		case 'k':
			return BLACK;
		case 'g':
			return GREY;
		case 'd':
			return DARK;
		case 'y':
			return YELLOW;
		case 'b':
			return BLUE;
		case 'c':
			return CYAN;
		case 'p':
			return MAGENTA;
		case 'r':
			return RED;
		default:
			return WHITE;
	}
}

static unsigned int edge(unsigned int x, unsigned int y, unsigned int width,
						 unsigned int height) {
	const unsigned int across = x < width - 1U - x ? x : width - 1U - x;
	const unsigned int down = y < height - 1U - y ? y : height - 1U - y;
	return across < down ? across : down;
}

static uint32_t box_colour(const ControlsOverlay* bar, unsigned int x,
						   unsigned int y) {
	if (edge(x, y, BOX_WIDTH, BOX_HEIGHT) == 0) {
		return BLACK;
	}
	if (x < BOX_PAD || y < BOX_PAD || y >= BOX_PAD + BLOCK_HEIGHT) {
		return WHITE;
	}
	const unsigned int block = (x - BOX_PAD) / BLOCK_PITCH;
	const unsigned int column = (x - BOX_PAD) % BLOCK_PITCH;
	if (block >= bar->level || column >= BLOCK_WIDTH) {
		return WHITE;
	}
	if (!bar->muted) {
		return BLUE;
	}
	return edge(column, y - BOX_PAD, BLOCK_WIDTH, BLOCK_HEIGHT) == 0 ? GREY
																	 : WHITE;
}

static unsigned int bar_width(ControlKind kind) {
	return kind == CONTROL_EJECT ? EJECT_WIDTH : WIDTH;
}

static uint32_t bar_colour(const ControlsOverlay* bar, Icon* icon,
						   unsigned int x, unsigned int y) {
	const unsigned int border = edge(x, y, bar_width(bar->kind), HEIGHT);
	if (border == 0 || border == BEVEL) {
		return BLACK;
	}
	if (border < BEVEL) {
		return GREY;
	}
	if (bar->kind == CONTROL_EJECT) {
		if (x >= EJECT_WIDTH - ICON_X - ICON_SIZE * ICON_SCALE) {
			icon = &eject;
			x -= EJECT_WIDTH - 2 * ICON_X - ICON_SIZE * ICON_SCALE;
		}
	} else if (x >= BOX_X && x < BOX_X + BOX_WIDTH && y >= BOX_Y &&
			   y < BOX_Y + BOX_HEIGHT) {
		return box_colour(bar, x - BOX_X, y - BOX_Y);
	}
	if (x >= ICON_X && x < ICON_X + ICON_SIZE * ICON_SCALE && y >= ICON_Y &&
		y < ICON_Y + ICON_SIZE * ICON_SCALE) {
		return icon_colour(
			(*icon)[(y - ICON_Y) / ICON_SCALE][(x - ICON_X) / ICON_SCALE]);
	}
	return WHITE;
}

DisplayRect controls_overlay_place(ControlKind kind, DisplaySize output,
								   DisplayRotation rotation) {
	const bool turned = rotation != DISPLAY_ROTATION_0;
	const unsigned int across = turned ? output.height : output.width;
	const unsigned int down = turned ? output.width : output.height;
	const unsigned int scale =
		across >= 2 * DESIGN_WIDTH ? across / DESIGN_WIDTH : 1U;
	const unsigned int width = bar_width(kind) * scale;
	const unsigned int height = HEIGHT * scale;
	if (across < width || down < height + MARGIN * scale) {
		return (DisplayRect){0};
	}
	return (DisplayRect){(across - width) / 2, down - height - MARGIN * scale,
						 width, height};
}

OverlaySpan controls_overlay_draw(const ControlsOverlay* bar, uint16_t* frame,
								  DisplaySize output,
								  DisplayRotation rotation) {
	const DisplayRect place =
		controls_overlay_place(bar->kind, output, rotation);
	if (bar->kind == CONTROL_HIDDEN || place.width == 0) {
		return (OverlaySpan){0};
	}
	const unsigned int scale = place.height / HEIGHT;
	Icon* icon = bar->kind == CONTROL_EJECT        ? &disc
				 : bar->kind == CONTROL_BRIGHTNESS ? &sun
				 : bar->muted                      ? &muted_speaker
												   : &speaker;
	size_t first = SIZE_MAX;
	size_t last = 0;
	for (unsigned int x = 0; x < place.width; x += scale) {
		for (unsigned int y = 0; y < place.height; y += scale) {
			const uint16_t colour =
				framebuffer_rgb565(bar_colour(bar, icon, x / scale, y / scale));
			for (unsigned int part = 0; part < scale * scale; part++) {
				const size_t at =
					display_pixel(output, rotation, place.x + x + part / scale,
								  place.y + y + part % scale);
				frame[at] = colour;
				first = at < first ? at : first;
				last = at > last ? at : last;
			}
		}
	}
	return (OverlaySpan){first, last - first + 1U};
}
