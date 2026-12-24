#include "windows-internal.h"

enum { OBJECT_PEN = 1, OBJECT_BRUSH = 2 };

static const uint8_t HATCH[HATCHES][8] = {
	{0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00},
	{0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08},
	{0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01},
	{0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80},
	{0x08, 0x08, 0x08, 0x08, 0xFF, 0x08, 0x08, 0x08},
	{0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}};

void windows_load_mode(Call* call, Far far, DrawMode* mode) {
	enum { COPY_PEN = 13 };
	uint8_t bytes[24];
	*mode =
		(DrawMode){.rop2 = COPY_PEN, .mode = MODE_OPAQUE, .text = 0x00FFFFFF};
	if (far_is_null(far) ||
		!windows_far_read(call, far, bytes, sizeof(bytes))) {
		return;
	}
	*mode = (DrawMode){.rop2 = get_word(bytes),
					   .mode = get_word(bytes + 2),
					   .background = get_dword(bytes + 4),
					   .text = get_dword(bytes + 8),
					   .total_break_extra = (int16_t)get_word(bytes + 12),
					   .break_extra = (int16_t)get_word(bytes + 14),
					   .break_error = (int16_t)get_word(bytes + 16),
					   .break_remainder = (int16_t)get_word(bytes + 18),
					   .break_count = (int16_t)get_word(bytes + 20),
					   .char_extra = (int16_t)get_word(bytes + 22)};
}

static uint32_t brush_bytes(const WindowsDisplay* windows) {
	return offsetof(PhysicalBrush, color) +
		   8 * (uint32_t)windows->depth->brush->bits;
}

void windows_load_brush(Call* call, Far far, PhysicalBrush* brush) {
	if (far_is_null(far) ||
		!windows_far_read(call, far, brush, brush_bytes(call->windows))) {
		*brush = (PhysicalBrush){.style = BRUSH_HOLLOW};
	}
}

uint32_t windows_enum_obj(Call* call) {
	static const uint8_t BASIC[BASIC_COLORS] = {0,  19, 13, 14, 16, 15, 17, 18,
												12, 7,  1,  2,  4,  3,  5,  6};
	const unsigned int style = windows_arg_word(call, 10);
	const unsigned int slot = windows_arg_word(call, 8);
	const Far far = windows_arg_far(call, 4);
	const uint32_t color = windows_static(BASIC[slot % BASIC_COLORS]);
	const unsigned int group = slot / BASIC_COLORS;
	uint8_t bytes[12] = {0};
	if (style == OBJECT_PEN && group < PEN_STYLES) {
		put_word(bytes, group);
		put_dword(bytes + 6, color);
		return windows_far_write(call, far, bytes, 10);
	}
	if (style == OBJECT_BRUSH && group <= HATCHES) {
		put_word(bytes, group ? BRUSH_HATCHED : BRUSH_SOLID);
		put_dword(bytes + 2, color);
		put_word(bytes + 6, group ? group - 1 : 0);
		put_dword(bytes + 8, 0x00FFFFFF);
		return windows_far_write(call, far, bytes, sizeof(bytes));
	}
	return 0;
}

static void realize_brush(Call* call, Far logical, PhysicalBrush* brush) {
	const WindowsDisplay* windows = call->windows;
	const unsigned int shift_x = windows_arg_word(call, 4) & 7;
	const unsigned int shift_y = windows_arg_word(call, 6) & 7;
	uint8_t in[12];
	Pixel color[64] = {0};
	Pixel turned[64];
	uint8_t lit[64] = {0};
	uint8_t hit[64];
	memset(hit, 1, sizeof(hit));
	windows_far_read(call, logical, in, sizeof(in));
	unsigned int style = get_word(in);
	const unsigned int hatch = get_word(in + 6);
	const uint32_t foreground = get_dword(in + 2);
	const Pixel ink = windows_physical_color(windows, foreground);
	if (style > BRUSH_PATTERN || (style == BRUSH_HATCHED && hatch >= HATCHES)) {
		style = BRUSH_SOLID;
	}
	if (style == BRUSH_SOLID) {
		if (windows_dither(windows, foreground, ink, color, lit)) {
			style = BRUSH_PATTERN;
		}
	} else if (style == BRUSH_HATCHED) {
		const Pixel background =
			windows_realized_color(windows, get_dword(in + 8));
		for (int i = 0; i < 64; i++) {
			hit[i] = HATCH[hatch][i >> 3] >> (7 - (i & 7)) & 1;
			color[i] = hit[i] ? ink : background;
			lit[i] = windows_bright(windows, color[i]);
		}
	} else if (style == BRUSH_PATTERN) {
		Surface pattern;
		if (!windows_pdevice(call, far_pointer(in + 2), &pattern) ||
			pattern.screen || pattern.width < 8 || pattern.height < 8 ||
			!windows_probe_bits(call, &pattern, (Rect){0, 0, 8, 8}, false)) {
			style = BRUSH_HOLLOW;
		} else {
			for (int y = 0; y < 8; y++) {
				windows_read_pixels(call, &pattern, 0, y, 8, color + y * 8);
			}
			for (int i = 0; i < 64; i++) {
				lit[i] = pattern.mono ? color[i] != BLACK
									  : windows_bright(windows, color[i]);
			}
			style = pattern.mono ? BRUSH_MONO_PATTERN : BRUSH_PATTERN;
		}
	}
	*brush = (PhysicalBrush){.style = (uint8_t)style};
	for (unsigned int y = 0; y < 8; y++) {
		for (unsigned int x = 0; x < 8; x++) {
			const unsigned int from =
				((y - shift_y) & 7) * 8 + ((x - shift_x) & 7);
			turned[y * 8 + x] = color[from];
			brush->mono[y] |= (uint8_t)(lit[from] << (7 - x));
			brush->mask[y] |= (uint8_t)(hit[from] << (7 - x));
		}
	}
	windows->depth->brush->write(brush->color, 0, 1, 64, turned);
}

uint32_t windows_realize_object(Call* call) {
	const int style = windows_arg_int(call, 16);
	const Far logical = windows_arg_far(call, 12);
	const Far out = windows_arg_far(call, 8);
	if (style < 0) {
		return 1;
	}
	if (style == OBJECT_PEN) {
		uint8_t in[10];
		uint8_t bytes[PEN_BYTES] = {0};
		if (far_is_null(out)) {
			return PEN_BYTES;
		}
		windows_far_read(call, logical, in, sizeof(in));
		const bool plain =
			get_word(in) > PEN_NONE || (int16_t)get_word(in + 2) > 1;
		put_word(bytes, plain ? PEN_SOLID : get_word(in));
		put_dword(bytes + 4,
				  windows_physical_color(call->windows, get_dword(in + 6)));
		windows_far_write(call, out, bytes, sizeof(bytes));
		return PEN_BYTES;
	}
	if (style == OBJECT_BRUSH) {
		const uint32_t size = brush_bytes(call->windows);
		PhysicalBrush brush;
		if (!far_is_null(out)) {
			realize_brush(call, logical, &brush);
			windows_far_write(call, out, &brush, size);
		}
		return size;
	}
	return 0;
}
