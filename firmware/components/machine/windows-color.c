#include "windows-internal.h"

enum {
	STATIC_COLORS = 20,
	STATIC_LOW = 10,
	PALETTE_INDEXED = 0x01,
	INDEXED = 0xFF
};

static const uint8_t STATIC_RGB[STATIC_COLORS][3] = {
	{0, 0, 0},       {128, 0, 0},     {0, 128, 0},     {128, 128, 0},
	{0, 0, 128},     {128, 0, 128},   {0, 128, 128},   {192, 192, 192},
	{192, 220, 192}, {166, 202, 240}, {255, 251, 240}, {160, 160, 164},
	{128, 128, 128}, {255, 0, 0},     {0, 255, 0},     {255, 255, 0},
	{0, 0, 255},     {255, 0, 255},   {0, 255, 255},   {255, 255, 255}};

static const uint8_t BAYER[64] = {
	0,  32, 8,  40, 2,  34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26,
	12, 44, 4,  36, 14, 46, 6,  38, 60, 28, 52, 20, 62, 30, 54, 22,
	3,  35, 11, 43, 1,  33, 9,  41, 51, 19, 59, 27, 49, 17, 57, 25,
	15, 47, 7,  39, 13, 45, 5,  37, 63, 31, 55, 23, 61, 29, 53, 21};

static const uint8_t VGA_RGB[VGA_COLORS][3] = {
	{0, 0, 0},       {0, 0, 128},   {0, 128, 0},   {0, 128, 128},
	{128, 0, 0},     {128, 0, 128}, {128, 128, 0}, {128, 128, 128},
	{192, 192, 192}, {0, 0, 255},   {0, 255, 0},   {0, 255, 255},
	{255, 0, 0},     {255, 0, 255}, {255, 255, 0}, {255, 255, 255}};

static uint32_t swapped(uint32_t rgb) {
	return (rgb & 0xFF) << 16 | (rgb & 0xFF00) | (rgb >> 16 & 0xFF);
}

static unsigned int luma(uint32_t rgb) {
	return (5 * (rgb >> 8 & 0xFF) + 3 * (rgb & 0xFF) + (rgb >> 16 & 0xFF) +
			4) >>
		   3;
}

static bool light(uint32_t rgb) {
	enum { HALF = 3 * 255 / 2 };
	return (rgb & 0xFF) + (rgb >> 8 & 0xFF) + (rgb >> 16 & 0xFF) >= HALF;
}

uint32_t windows_static(unsigned int entry) {
	return rgb_of(STATIC_RGB[entry]);
}

static uint8_t static_slot(unsigned int entry) {
	return (uint8_t)(entry < STATIC_LOW ? entry
										: COLORS - STATIC_COLORS + entry);
}

static uint32_t static_rgb(unsigned int slot) {
	return windows_static(slot < STATIC_LOW ? slot
											: slot - (COLORS - STATIC_COLORS));
}

static bool is_static(uint32_t color) {
	const uint32_t slot = color & 0xFFFFFF;
	return slot < STATIC_LOW || (slot >= COLORS - STATIC_LOW && slot < COLORS);
}

static unsigned int closest(const uint8_t (*colors)[3], unsigned int count,
							uint32_t rgb) {
	const int red = (int)(rgb & 0xFF);
	const int green = (int)(rgb >> 8 & 0xFF);
	const int blue = (int)(rgb >> 16 & 0xFF);
	unsigned int best = 0;
	int distance = INT32_MAX;
	for (unsigned int i = 0; i < count; i++) {
		const int dr = red - colors[i][0];
		const int dg = green - colors[i][1];
		const int db = blue - colors[i][2];
		const int d = dr * dr + dg * dg + db * db;
		if (d < distance) {
			distance = d;
			best = i;
		}
	}
	return best;
}

static void closest_row(const uint8_t (*colors)[3], unsigned int entries,
						uint32_t* values, int count) {
	uint32_t last = 0;
	unsigned int found = 0;
	for (int i = 0; i < count; i++) {
		if (i == 0 || values[i] != last) {
			last = values[i];
			found = closest(colors, entries, swapped(last));
		}
		values[i] = found;
	}
}

static void read_bits(const uint8_t* from, ptrdiff_t first, ptrdiff_t step,
					  int count, Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		const ptrdiff_t at = first + i;
		pixels[i] = from[(at >> 3) * step] & 0x80 >> (at & 7) ? ALL : BLACK;
	}
}

static void write_bits(uint8_t* to, ptrdiff_t first, ptrdiff_t step, int count,
					   const Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		const ptrdiff_t at = first + i;
		const int mask = 0x80 >> (at & 7);
		uint8_t* byte = to + (at >> 3) * step;
		*byte = (uint8_t)(pixels[i] & 1 ? *byte | mask : *byte & ~mask);
	}
}

static void read_nibbles(const uint8_t* from, ptrdiff_t first, ptrdiff_t step,
						 int count, Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		const ptrdiff_t at = first + i;
		pixels[i] = (from[(at >> 1) * step] >> (at & 1 ? 0 : 4) & 15) * DOUBLED;
	}
}

static void write_nibbles(uint8_t* to, ptrdiff_t first, ptrdiff_t step,
						  int count, const Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		const ptrdiff_t at = first + i;
		const unsigned int mask = at & 1 ? 0x0F : 0xF0;
		uint8_t* byte = to + (at >> 1) * step;
		*byte = (uint8_t)((*byte & ~mask) | (pixels[i] & mask));
	}
}

static void read_bytes(const uint8_t* from, ptrdiff_t first, ptrdiff_t step,
					   int count, Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		pixels[i] = from[first + i * step];
	}
}

static void write_bytes(uint8_t* to, ptrdiff_t first, ptrdiff_t step, int count,
						const Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		to[first + i * step] = (uint8_t)pixels[i];
	}
}

static void read_words(const uint8_t* from, ptrdiff_t first, ptrdiff_t step,
					   int count, Pixel* pixels) {
	const uint16_t* words = (const uint16_t*)from;
	for (int i = 0; i < count; i++) {
		pixels[i] = words[first + i * step];
	}
}

static void write_words(uint8_t* to, ptrdiff_t first, ptrdiff_t step, int count,
						const Pixel* pixels) {
	uint16_t* words = (uint16_t*)to;
	for (int i = 0; i < count; i++) {
		words[first + i * step] = (uint16_t)pixels[i];
	}
}

static void read_triples(const uint8_t* from, ptrdiff_t first, ptrdiff_t step,
						 int count, Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		pixels[i] = rgb_of(from + (first + i * step) * 3);
	}
}

static void write_triples(uint8_t* to, ptrdiff_t first, ptrdiff_t step,
						  int count, const Pixel* pixels) {
	for (int i = 0; i < count; i++) {
		uint8_t* triple = to + (first + i * step) * 3;
		put_word(triple, pixels[i] & 0xFFFF);
		triple[2] = (uint8_t)(pixels[i] >> 16);
	}
}

static void read_narrowed(const uint8_t* from, ptrdiff_t first, ptrdiff_t step,
						  int count, Pixel* pixels) {
	const uint16_t* words = (const uint16_t*)from;
	for (int i = 0; i < count; i++) {
		pixels[i] = widen565(words[first + i * step]);
	}
}

static void write_narrowed(uint8_t* to, ptrdiff_t first, ptrdiff_t step,
						   int count, const Pixel* pixels) {
	uint16_t* words = (uint16_t*)to;
	for (int i = 0; i < count; i++) {
		words[first + i * step] = framebuffer_rgb565(pixels[i]);
	}
}

const Format WINDOWS_BITS = {1, read_bits, write_bits};
const Format WINDOWS_NIBBLES = {4, read_nibbles, write_nibbles};
const Format WINDOWS_BYTES = {8, read_bytes, write_bytes};
static const Format WORDS = {16, read_words, write_words};
const Format WINDOWS_TRIPLES = {24, read_triples, write_triples};
static const Format NARROWED = {16, read_narrowed, write_narrowed};

static void widen_slots(const WindowsDisplay* windows, uint32_t* values,
						int count) {
	for (int i = 0; i < count; i++) {
		values[i] = swapped(
			rgb_of(windows->palette[windows->translate[values[i] & 0xFF]]));
	}
}

static void widen_words(const WindowsDisplay* windows, uint32_t* values,
						int count) {
	(void)windows;
	for (int i = 0; i < count; i++) {
		values[i] = widen565(values[i]);
	}
}

static void keep_true(const WindowsDisplay* windows, uint32_t* values,
					  int count) {
	(void)windows;
	for (int i = 0; i < count; i++) {
		values[i] &= 0xFFFFFF;
	}
}

static void narrow_fixed(const WindowsDisplay* windows, uint32_t* values,
						 int count) {
	(void)windows;
	closest_row(VGA_RGB, VGA_COLORS, values, count);
	for (int i = 0; i < count; i++) {
		values[i] *= DOUBLED;
	}
}

static void narrow_static(const WindowsDisplay* windows, uint32_t* values,
						  int count) {
	(void)windows;
	closest_row(STATIC_RGB, STATIC_COLORS, values, count);
	for (int i = 0; i < count; i++) {
		values[i] = static_slot(values[i]);
	}
}

static void narrow_words(const WindowsDisplay* windows, uint32_t* values,
						 int count) {
	(void)windows;
	for (int i = 0; i < count; i++) {
		values[i] = framebuffer_rgb565(values[i]);
	}
}

static const Depth DEPTHS[] = {{.bitmap = &WINDOWS_NIBBLES,
								.brush = &WINDOWS_BYTES,
								.cell = &WINDOWS_BYTES,
								.white = 0xFF,
								.basic = VGA_COLORS,
								.widen = widen_slots,
								.narrow = narrow_fixed},
							   {.bitmap = &WINDOWS_BYTES,
								.brush = &WINDOWS_BYTES,
								.cell = &WINDOWS_BYTES,
								.white = 0xFF,
								.tag = PHYSICAL,
								.basic = STATIC_COLORS,
								.palette = COLORS,
								.raster = 0x0100,
								.widen = widen_slots,
								.narrow = narrow_static},
							   {.bitmap = &WORDS,
								.brush = &WORDS,
								.cell = &WORDS,
								.white = 0xFFFF,
								.basic = STATIC_COLORS,
								.widen = widen_words,
								.narrow = narrow_words},
							   {.bitmap = &WINDOWS_TRIPLES,
								.brush = &WINDOWS_TRIPLES,
								.cell = &NARROWED,
								.white = 0xFFFFFF,
								.basic = STATIC_COLORS,
								.widen = keep_true,
								.narrow = keep_true}};

const Depth* windows_depth(unsigned int bits) {
	for (size_t i = 0; i < sizeof(DEPTHS) / sizeof(*DEPTHS); i++) {
		if (DEPTHS[i].bitmap->bits == (int)bits) {
			return &DEPTHS[i];
		}
	}
	return NULL;
}

static unsigned int depth_bits(const WindowsDisplay* windows) {
	return (unsigned int)windows->depth->bitmap->bits;
}

static bool has_palette(const WindowsDisplay* windows) {
	return windows->depth->palette != 0;
}

static uint32_t widen(const WindowsDisplay* windows, Pixel color) {
	windows->depth->widen(windows, &color, 1);
	return swapped(color);
}

static Pixel narrow(const WindowsDisplay* windows, uint32_t rgb) {
	uint32_t value = swapped(rgb);
	windows->depth->narrow(windows, &value, 1);
	return value;
}

bool windows_bright(const WindowsDisplay* windows, Pixel color) {
	const uint32_t rgb = widen(windows, color);
	return has_palette(windows) ? luma(rgb) > 128 : light(rgb);
}

Pixel windows_physical_color(const WindowsDisplay* windows, uint32_t color) {
	const bool slot = has_palette(windows) ? color >> 24 != 0
										   : color >> 24 == INDEXED ||
												 color >> 24 == PALETTE_INDEXED;
	if (!slot) {
		return narrow(windows, color);
	}
	return !has_palette(windows) && is_static(color)
			   ? narrow(windows, static_rgb(color & 0xFF))
			   : color & windows->depth->white;
}

Pixel windows_realized_color(const WindowsDisplay* windows, uint32_t color) {
	return has_palette(windows) ? windows_physical_color(windows, color)
								: color & windows->depth->white;
}

const uint8_t* windows_palette_translate(const WindowsDisplay* windows,
										 bool from, bool to) {
	if (from == to || windows->identity) {
		return NULL;
	}
	return to ? windows->translate : windows->inverse;
}

Pixel windows_surface_color(const WindowsDisplay* windows,
							const Surface* surface, uint32_t color) {
	Pixel value = color & windows->depth->white;
	if (surface->mono) {
		return windows_bright(windows, value) ? ALL : BLACK;
	}
	if (surface->format == &NARROWED) {
		value = widen565(framebuffer_rgb565(value));
	}
	return value;
}

Pixel windows_translated_color(const WindowsDisplay* windows,
							   const Surface* surface, uint32_t color) {
	const Pixel value = windows_surface_color(windows, surface, color);
	const uint8_t* shift =
		windows_palette_translate(windows, false, surface->screen);
	return shift != NULL ? shift[(uint8_t)value] : value;
}

bool windows_dither(const WindowsDisplay* windows, uint32_t color, Pixel ink,
					Pixel* pixels, uint8_t* lit) {
	static const uint8_t DARK[8] = {0, 1, 2, 3, 4, 5, 6, 248};
	static const uint8_t FULL[8] = {0, 249, 250, 251, 252, 253, 254, 255};
	const bool given = color >> 24 != 0;
	const uint32_t shown = widen(windows, ink);
	const unsigned int level = luma(given ? shown : color) * 64 / 288;
	const bool dithered =
		is_8bpp(windows) && !given &&
		(has_palette(windows) ? static_rgb(ink) : shown) != color;
	const unsigned int red = color & 0xFF;
	const unsigned int green = color >> 8 & 0xFF;
	const unsigned int blue = color >> 16 & 0xFF;
	const bool dark = red <= 128 && green <= 128 && blue <= 128;
	const unsigned int shift = dark ? 7 : 8;
	Pixel shades[8];
	for (int i = 0; i < 8; i++) {
		shades[i] = dithered
						? narrow(windows, static_rgb(dark ? DARK[i] : FULL[i]))
						: ink;
	}
	for (int i = 0; i < 64; i++) {
		const unsigned int threshold = BAYER[i];
		pixels[i] = shades[((red * 65) >> shift > threshold) |
						   ((green * 65) >> shift > threshold) << 1 |
						   ((blue * 65) >> shift > threshold) << 2];
		lit[i] = ink == windows->depth->white || level > threshold;
	}
	if (is_8bpp(windows) && !dithered) {
		memset(lit, windows_bright(windows, ink), 64);
	}
	return dithered;
}

static void set_color(WindowsDisplay* windows, unsigned int slot,
					  const uint8_t* rgb) {
	memcpy(windows->palette[slot], rgb, 3);
	windows->ready[slot] = framebuffer_rgb565(swapped(rgb_of(rgb)));
}

static void identity(WindowsDisplay* windows) {
	for (int i = 0; i < COLORS; i++) {
		windows->translate[i] = windows->inverse[i] = (uint8_t)i;
	}
	windows->identity = true;
}

void windows_first_palette(WindowsDisplay* windows) {
	const uint8_t black[3] = {0};
	const bool fixed = windows->depth->basic == VGA_COLORS;
	for (unsigned int i = 0; i < COLORS; i++) {
		set_color(windows, i, fixed ? VGA_RGB[i % VGA_COLORS] : black);
	}
	for (unsigned int i = 0; !fixed && i < STATIC_COLORS; i++) {
		set_color(windows, static_slot(i), STATIC_RGB[i]);
	}
	identity(windows);
}

bool windows_entry(const WindowsDisplay* windows, unsigned int entry,
				   uint32_t* rgb) {
	if (entry >= (depth_bits(windows) == 4 ? VGA_COLORS : COLORS)) {
		return false;
	}
	*rgb = rgb_of(windows->palette[entry]);
	return true;
}

uint32_t windows_set_palette(Call* call) {
	const unsigned int start = windows_arg_word(call, 10);
	const unsigned int count = windows_arg_word(call, 8);
	const Far colors = windows_arg_far(call, 4);
	if (!has_palette(call->windows) ||
		!windows_far_probe(call, colors, count * QUAD_BYTES, false)) {
		return 0;
	}
	for (unsigned int i = 0; i < count && start + i < COLORS; i++) {
		uint8_t quad[QUAD_BYTES];
		windows_far_read(call, far_add(colors, i * QUAD_BYTES), quad,
						 sizeof(quad));
		set_color(call->windows, start + i, quad);
	}
	if (call->windows->shown) {
		const Surface screen = windows_screen(call);
		windows_mark(call->windows, surface_rect(&screen));
	}
	return 0;
}

uint32_t windows_get_palette(Call* call) {
	const unsigned int start = windows_arg_word(call, 10);
	const unsigned int count = windows_arg_word(call, 8);
	const Far colors = windows_arg_far(call, 4);
	for (unsigned int i = 0;
		 has_palette(call->windows) && i < count && start + i < COLORS; i++) {
		const uint32_t rgb = rgb_of(call->windows->palette[start + i]);
		windows_far_write(call, far_add(colors, i * QUAD_BYTES), &rgb,
						  sizeof(rgb));
	}
	return 0;
}

uint32_t windows_set_palette_translate(Call* call) {
	WindowsDisplay* windows = call->windows;
	const Far indexes = windows_arg_far(call, 4);
	uint16_t table[COLORS];
	if (!has_palette(windows)) {
		return 0;
	}
	if (far_is_null(indexes)) {
		identity(windows);
		return 0;
	}
	if (!windows_far_read(call, indexes, table, sizeof(table))) {
		return 0;
	}
	windows->identity = true;
	for (int i = COLORS - 1; i >= 0; i--) {
		windows->translate[i] = (uint8_t)table[i];
		windows->inverse[windows->translate[i]] = (uint8_t)i;
		windows->identity = windows->identity && windows->translate[i] == i;
	}
	return 0;
}

uint32_t windows_get_palette_translate(Call* call) {
	uint16_t table[COLORS];
	if (!has_palette(call->windows)) {
		return 0;
	}
	for (int i = 0; i < COLORS; i++) {
		table[i] = call->windows->translate[i];
	}
	windows_far_write(call, windows_arg_far(call, 4), table, sizeof(table));
	return 0;
}

uint32_t windows_update_colors(Call* call) {
	const int x = windows_arg_int(call, 14);
	const int y = windows_arg_int(call, 12);
	const Surface screen = windows_screen(call);
	const Source source = {
		.read = windows_color_table_row, .surface = screen, .target = &screen};
	const Drawing job = {
		.target = &screen, .source = &source, .rop = ROP_SRCCOPY};
	Rect box = {x, y, x + windows_arg_word(call, 10),
				y + windows_arg_word(call, 8)};
	if (has_palette(call->windows) &&
		windows_color_table(call, windows_arg_far(call, 4), COLORS) &&
		windows_clip(&box, surface_rect(&screen))) {
		windows_exclude_cursor(call, &screen, box);
		windows_draw(call, &job, &box, 1);
	}
	return 0;
}

static uint32_t palette_info(Call* call) {
	const WindowsDisplay* windows = call->windows;
	const Far out = windows_arg_far(call, 4);
	Pixel slot = windows_physical_color(windows, windows_arg_dword(call, 8));
	Surface target;
	if (!far_is_null(out)) {
		if (!windows_pdevice(call, windows_arg_far(call, 12), &target)) {
			return 0;
		}
		if (target.mono) {
			slot =
				windows_bright(windows, slot) ? windows->depth->white : BLACK;
		}
		const uint32_t stored = PHYSICAL | slot;
		windows_far_write(call, out, &stored, sizeof(stored));
	}
	return is_static(slot) ? static_rgb(slot) : PHYSICAL | slot;
}

uint32_t windows_color_info(Call* call) {
	const WindowsDisplay* windows = call->windows;
	if (has_palette(windows)) {
		return palette_info(call);
	}
	const uint32_t color = windows_arg_dword(call, 8);
	const Far out = windows_arg_far(call, 4);
	uint32_t stored = windows_physical_color(windows, color);
	uint32_t shown = widen(windows, stored);
	Surface target;
	if (far_is_null(out)) {
		if (color >> 24 != INDEXED) {
			return widen(windows, color);
		}
		return is_static(color) ? static_rgb(color & 0xFF) : color;
	}
	if (!windows_pdevice(call, windows_arg_far(call, 12), &target)) {
		return 0;
	}
	if (target.mono) {
		shown = light(color >> 24 ? shown : color) ? 0x00FFFFFF : 0;
		stored = shown;
	}
	windows_far_write(call, out, &stored, sizeof(stored));
	return shown;
}

bool windows_color_table(Call* call, Far table, uint32_t entries) {
	const WindowsDisplay* windows = call->windows;
	Pixel* map = call->windows->scratch;
	memset(map, 0, COLORS * sizeof(*map));
	if (!has_palette(windows)) {
		const bool pulled =
			windows_far_read(call, table, map, entries * QUAD_BYTES);
		windows->depth->narrow(windows, map, (int)entries);
		return pulled;
	}
	const uint8_t* slots = (const uint8_t*)(map + COLORS);
	const bool pulled =
		windows_far_read(call, table, map + COLORS, entries * 2);
	for (uint32_t i = 0; i < entries; i++) {
		map[i] = slots[i * 2];
	}
	return pulled;
}

void windows_color_table_row(Call* call, const Source* source, int x, int y,
							 int count, Pixel* pixels) {
	const WindowsDisplay* windows = call->windows;
	const Surface* target = source->target;
	const int bits = source->surface.format->bits;
	windows_read_pixels(call, &source->surface, x, y, count, pixels);
	if (bits < 24) {
		for (int i = 0; i < count; i++) {
			pixels[i] = windows->scratch[pixels[i] & ((1u << bits) - 1)];
		}
	} else if (has_palette(windows)) {
		closest_row(windows->palette, COLORS, pixels, count);
		for (int i = 0; !target->screen && i < count; i++) {
			pixels[i] = windows->inverse[pixels[i]];
		}
	} else {
		windows->depth->narrow(windows, pixels, count);
	}
	for (int i = 0; target->mono && i < count; i++) {
		pixels[i] = windows_surface_color(windows, target, pixels[i]);
	}
}

static unsigned int code_depth(const WindowsDisplay* windows,
							   unsigned int depth) {
	return depth_bits(windows) == 4 && depth == 8 ? 4 : depth;
}

static uint32_t code_rgb(unsigned int depth, unsigned int code) {
	if (depth == 1) {
		return code ? 0x00FFFFFF : 0;
	}
	if (depth == 8) {
		return (code >> 5) * 36 | ((code >> 2 & 7) * 36) << 8 |
			   ((code & 3) * 85) << 16;
	}
	return rgb_of(VGA_RGB[code]);
}

static uint8_t code_near(unsigned int depth, uint32_t rgb) {
	if (depth == 1) {
		return light(rgb);
	}
	if (depth == 8) {
		return (uint8_t)((rgb & 0xE0) | (rgb >> 13 & 7) << 2 | (rgb >> 22 & 3));
	}
	return (uint8_t)closest(VGA_RGB, VGA_COLORS, rgb);
}

const uint8_t* windows_dib_translate(Call* call, bool mono, unsigned int depth,
									 Far translate, Far info, Far colors) {
	enum { COLORS_USED = 32 };
	const WindowsDisplay* windows = call->windows;
	uint32_t* table = call->windows->scratch;
	const uint32_t all = 0;
	if (has_palette(windows) ? depth != 8 : mono && !far_is_null(translate)) {
		windows_far_read(call, translate, table,
						 (has_palette(windows) ? COLORS : 2) *
							 (depth == 24 ? QUAD_BYTES : 1));
		return (const uint8_t*)table;
	}
	if (!has_palette(windows) && depth != 24) {
		const unsigned int used = code_depth(windows, depth);
		for (unsigned int i = 0; i < 1u << depth; i++) {
			table[i] = i < 1u << used ? swapped(code_rgb(used, i)) : 0;
		}
		windows_far_write(call, colors, table, QUAD_BYTES << depth);
		windows_far_write(call, far_add(info, COLORS_USED), &all, sizeof(all));
	}
	return NULL;
}

void windows_dib_row(Call* call, const Source* source, int x, int y, int count,
					 Pixel* pixels) {
	const WindowsDisplay* windows = call->windows;
	const uint8_t* given = source->with;
	const unsigned int depth = (unsigned int)source->target->format->bits;
	windows_read_pixels(call, &source->surface, x, y, count, pixels);
	if (given != NULL) {
		for (int i = 0; i < count; i++) {
			const unsigned int slot =
				has_palette(windows) ? pixels[i] & 0xFF : pixels[i] != BLACK;
			pixels[i] = depth == 24
							? get_dword(given + (size_t)slot * QUAD_BYTES)
							: given[slot];
		}
	} else if (!has_palette(windows)) {
		windows->depth->widen(windows, pixels, count);
		uint32_t last = BLACK;
		uint32_t code = 0;
		for (int i = 0; depth != 24 && i < count; i++) {
			if (i == 0 || pixels[i] != last) {
				last = pixels[i];
				code = code_near(code_depth(windows, depth), swapped(last));
			}
			pixels[i] = code;
		}
	}
	for (int i = 0; depth == 4 && i < count; i++) {
		pixels[i] = (pixels[i] & 15) * DOUBLED;
	}
}
