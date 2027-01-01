#ifndef WINDOWS_INTERNAL_H
#define WINDOWS_INTERNAL_H
#include <string.h>

#include "machine-internal.h"

typedef enum {
	STATUS_DONE = 0,
	STATUS_TOUCH_READ = 1,
	STATUS_TOUCH_WRITE = 2,
	STATUS_LOST = 3
} CallStatus;

enum { CURSOR_SIZE = 32, WINDOWS_SCRATCH = 4096, WINDOWS_COLORS = 256 };

enum {
	CHUNK = 256,
	DEVICE_BYTES = 32,
	COLORS = WINDOWS_COLORS,
	VGA_COLORS = 16,
	DOUBLED = 0x11,
	BASIC_COLORS = 16,
	QUAD_BYTES = 4
};

enum {
	ROP_BLACKNESS = 0x00,
	ROP_SRCCOPY = 0xCC,
	ROP_STENCIL = 0xE2,
	ROP_PATCOPY = 0xF0,
	ROP_WHITENESS = 0xFF
};

enum { MODE_TRANSPARENT = 1, MODE_OPAQUE = 2 };

enum {
	BRUSH_SOLID = 0,
	BRUSH_HOLLOW = 1,
	BRUSH_HATCHED = 2,
	BRUSH_PATTERN = 3,
	BRUSH_MONO_PATTERN = 4,
	HATCHES = 6
};

enum { PEN_SOLID = 0, PEN_NONE = 5, PEN_STYLES = 5, PEN_BYTES = 8 };

typedef struct {
	int left;
	int top;
	int right;
	int bottom;
} Rect;

typedef struct {
	bool set;
	bool drawn;
	int x;
	int y;
	int hot_x;
	int hot_y;
	int width;
	int height;
	Rect box;
	uint8_t keep[CURSOR_SIZE * CURSOR_SIZE / 8];
	uint8_t flip[CURSOR_SIZE * CURSOR_SIZE / 8];
	uint16_t under[CURSOR_SIZE * CURSOR_SIZE];
} Cursor;

struct WindowsDisplay {
	bool shown;
	bool panel;
	bool changed;
	const struct WindowsDepth* depth;
	int width;
	int height;
	void* cells;
	ptrdiff_t across;
	ptrdiff_t down;
	Rect change;
	bool bar_wanted;
	bool bar_drawn;
	unsigned int bar_seen;
	unsigned int bar_shape;
	Rect bar;
	Cursor cursor;
	bool identity;
	uint8_t palette[WINDOWS_COLORS][3];
	uint8_t translate[WINDOWS_COLORS];
	uint8_t inverse[WINDOWS_COLORS];
	uint16_t ready[WINDOWS_COLORS];
	uint32_t scratch[WINDOWS_SCRATCH / sizeof(uint32_t)];
};

typedef uint32_t Pixel;

enum : Pixel {
	BLACK = 0,
	ALL = 0xFFFFFFFF,
	PHYSICAL = 0xFF000000,
	FAILED = 0x80000000
};

typedef struct {
	uint16_t selector;
	uint32_t offset;
} Far;

typedef struct {
	Machine* machine;
	WindowsDisplay* windows;
	CPUI386* cpu;
	Far frame;
	Far touch;
	CallStatus status;
} Call;

typedef struct {
	uint16_t rop2;
	uint16_t mode;
	uint32_t background;
	uint32_t text;
	int16_t total_break_extra;
	int16_t break_extra;
	int16_t break_error;
	int16_t break_remainder;
	int16_t break_count;
	int16_t char_extra;
} DrawMode;

typedef struct {
	alignas(uint32_t) uint8_t style;
	uint8_t unused[3];
	uint8_t mono[8];
	uint8_t mask[8];
	uint8_t color[64 * 3];
} PhysicalBrush;

typedef struct {
	int bits;
	void (*read)(const uint8_t* from, ptrdiff_t first, ptrdiff_t step,
				 int count, Pixel* pixels);
	void (*write)(uint8_t* to, ptrdiff_t first, ptrdiff_t step, int count,
				  const Pixel* pixels);
} Format;

extern const Format WINDOWS_BITS;
extern const Format WINDOWS_NIBBLES;
extern const Format WINDOWS_BYTES;
extern const Format WINDOWS_TRIPLES;

typedef struct {
	const Format* format;
	bool screen;
	bool mono;
	int width;
	int height;
	uint32_t pitch;
	void* origin;
	ptrdiff_t across;
	ptrdiff_t down;
	Far bits;
	uint16_t step;
	uint16_t scans;
} Surface;

typedef struct WindowsDepth {
	const Format* bitmap;
	const Format* brush;
	const Format* cell;
	Pixel white;
	Pixel tag;
	uint16_t basic;
	uint16_t palette;
	uint16_t raster;
	void (*widen)(const WindowsDisplay* windows, uint32_t* values, int count);
	void (*narrow)(const WindowsDisplay* windows, uint32_t* values, int count);
} Depth;

typedef struct Source {
	void (*read)(Call* call, const struct Source* source, int x, int y,
				 int count, Pixel* pixels);
	Surface surface;
	int x;
	int y;
	const Surface* target;
	Pixel set;
	Pixel clear;
	const void* with;
} Source;

typedef struct {
	const Surface* target;
	const Source* source;
	const PhysicalBrush* brush;
	Pixel ink;
	const DrawMode* mode;
	unsigned int rop;
} Drawing;

static inline uint16_t get_word(const uint8_t* bytes) {
	return (uint16_t)(bytes[0] | bytes[1] << 8);
}

static inline uint32_t get_dword(const uint8_t* bytes) {
	return get_word(bytes) | (uint32_t)get_word(bytes + 2) << 16;
}

static inline void put_word(uint8_t* bytes, unsigned int value) {
	bytes[0] = (uint8_t)value;
	bytes[1] = (uint8_t)(value >> 8);
}

static inline void put_dword(uint8_t* bytes, uint32_t value) {
	put_word(bytes, value & 0xFFFF);
	put_word(bytes + 2, value >> 16);
}

static inline Far far_pointer(const uint8_t* bytes) {
	return (Far){.selector = get_word(bytes + 2), .offset = get_word(bytes)};
}

static inline Far far_add(Far far, uint32_t bytes) {
	far.offset += bytes;
	return far;
}

static inline bool far_is_null(Far far) {
	return far.selector == 0 && far.offset == 0;
}

static inline uint32_t rgb_of(const uint8_t* rgb) {
	return rgb[0] | (uint32_t)rgb[1] << 8 | (uint32_t)rgb[2] << 16;
}

static inline uint32_t widen565(uint32_t color) {
	const uint32_t red = color >> 11 & 0x1F;
	const uint32_t green = color >> 5 & 0x3F;
	const uint32_t blue = color & 0x1F;
	return (red << 3 | (red & 1 ? 7 : 0)) << 16 |
		   (green << 2 | (green & 1 ? 3 : 0)) << 8 |
		   (blue << 3 | (blue & 1 ? 7 : 0));
}

static inline bool is_8bpp(const WindowsDisplay* windows) {
	return windows->depth->cell == &WINDOWS_BYTES;
}

static inline Rect surface_rect(const Surface* surface) {
	return (Rect){0, 0, surface->width, surface->height};
}

static inline uint8_t* cells_at(const Surface* surface, int x, int y) {
	return (uint8_t*)surface->origin +
		   (x * surface->across + y * surface->down) *
			   ((surface->format->bits + 7) / 8);
}

static inline Rect shifted(Rect box, int x, int y) {
	return (Rect){box.left + x, box.top + y, box.right + x, box.bottom + y};
}

static inline bool uses_pattern(unsigned int rop) {
	return ((rop >> 4 ^ rop) & 0x0F) != 0;
}

static inline bool uses_source(unsigned int rop) {
	return ((rop >> 2 ^ rop) & 0x33) != 0;
}

bool windows_far_probe(Call* call, Far far, uint32_t size, bool write);
bool windows_far_read(Call* call, Far far, void* to, uint32_t size);
bool windows_far_write(Call* call, Far far, const void* from, uint32_t size);
Far windows_arg_far(Call* call, unsigned int at);
uint32_t windows_arg_dword(Call* call, unsigned int at);
uint16_t windows_arg_word(Call* call, unsigned int at);
int windows_arg_int(Call* call, unsigned int at);
bool windows_clip(Rect* box, Rect limit);
bool windows_clip_to(Call* call, Rect* box, Far rectangle);
Surface windows_screen(const Call* call);
bool windows_pdevice(Call* call, Far device, Surface* surface);
bool windows_probe_bits(Call* call, const Surface* surface, Rect box,
						bool write);
void windows_read_cells(Call* call, const Surface* surface, int x, int y,
						int count, void* cells);
void windows_read_pixels(Call* call, const Surface* surface, int x, int y,
						 int count, Pixel* pixels);
void windows_write_pixels(Call* call, const Surface* surface, int x, int y,
						  int count, const Pixel* pixels);
void windows_copy(Call* call, const Surface* target, int x, int y,
				  const Surface* source, int source_x, int source_y, int count);

const Depth* windows_depth(unsigned int bits);
uint32_t windows_static(unsigned int entry);
void windows_first_palette(WindowsDisplay* windows);
bool windows_bright(const WindowsDisplay* windows, Pixel color);
Pixel windows_physical_color(const WindowsDisplay* windows, uint32_t color);
Pixel windows_realized_color(const WindowsDisplay* windows, uint32_t color);
bool windows_dither(const WindowsDisplay* windows, uint32_t color, Pixel ink,
					Pixel* pixels, uint8_t* lit);
Pixel windows_surface_color(const WindowsDisplay* windows,
							const Surface* surface, uint32_t color);
Pixel windows_translated_color(const WindowsDisplay* windows,
							   const Surface* surface, uint32_t color);
const uint8_t* windows_palette_translate(const WindowsDisplay* windows,
										 bool from, bool to);
bool windows_entry(const WindowsDisplay* windows, unsigned int entry,
				   uint32_t* rgb);
bool windows_color_table(Call* call, Far table, uint32_t entries);
void windows_color_table_row(Call* call, const Source* source, int x, int y,
							 int count, Pixel* pixels);
const uint8_t* windows_dib_translate(Call* call, bool mono, unsigned int depth,
									 Far translate, Far info, Far colors);
void windows_dib_row(Call* call, const Source* source, int x, int y, int count,
					 Pixel* pixels);

void windows_draw(Call* call, const Drawing* job, const Rect* pieces,
				  int count);
void windows_flood(Call* call, const Surface* target, Rect box, Pixel ink);
void windows_plain_row(Call* call, const Source* source, int x, int y,
					   int count, Pixel* pixels);
void windows_tone_row(Call* call, const Source* source, int x, int y, int count,
					  Pixel* pixels);
Source windows_source(const WindowsDisplay* windows, const Surface* surface,
					  const Surface* target, const DrawMode* mode);
void windows_mark(WindowsDisplay* windows, Rect box);

void windows_load_mode(Call* call, Far far, DrawMode* mode);
void windows_load_brush(Call* call, Far far, PhysicalBrush* brush);

void windows_exclude_cursor(Call* call, const Surface* surface, Rect box);
void windows_cursor_show(Call* call);
void windows_bar_sync(Call* call);

uint32_t windows_bit_blt(Call* call);
uint32_t windows_color_info(Call* call);
uint32_t windows_output(Call* call);
uint32_t windows_pixel(Call* call);
uint32_t windows_realize_object(Call* call);
uint32_t windows_str_blt(Call* call);
uint32_t windows_scan_lr(Call* call);
uint32_t windows_ext_text_out(Call* call);
uint32_t windows_get_char_width(Call* call);
uint32_t windows_fast_border(Call* call);
uint32_t windows_device_bitmap_bits(Call* call);
uint32_t windows_dib_to_device(Call* call);
uint32_t windows_set_palette(Call* call);
uint32_t windows_get_palette(Call* call);
uint32_t windows_set_palette_translate(Call* call);
uint32_t windows_get_palette_translate(Call* call);
uint32_t windows_update_colors(Call* call);
uint32_t windows_set_cursor(Call* call);
uint32_t windows_move_cursor(Call* call);
uint32_t windows_enum_obj(Call* call);
#endif
