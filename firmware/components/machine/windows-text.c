#include "windows-internal.h"

typedef struct {
	Far base;
	uint32_t table;
	uint32_t entry;
	int height;
	unsigned int first;
	unsigned int span;
	unsigned int fallback;
	unsigned int gap;
} Font;

static bool load_font(Call* call, Far far, Font* font) {
	enum { HEADER = 66, FIELDS = 33, OLD = 0x200, OLD_TABLE = 52, TABLE = 82 };
	uint8_t bytes[HEADER + FIELDS];
	const uint8_t* fields = bytes + HEADER;
	if (far.offset < HEADER) {
		return false;
	}
	far.offset -= HEADER;
	if (!windows_far_read(call, far, bytes, sizeof(bytes))) {
		return false;
	}
	const bool old = get_word(bytes) == OLD;
	*font = (Font){.base = far,
				   .table = HEADER + (old ? OLD_TABLE : TABLE),
				   .entry = old ? 4 : 6,
				   .height = get_word(fields + 22),
				   .first = fields[29],
				   .span = (unsigned int)fields[30] - fields[29],
				   .fallback = fields[31],
				   .gap = fields[32]};
	return true;
}

static int glyph(Call* call, const Font* font, unsigned int character,
				 unsigned int* slot, uint32_t* offset) {
	uint8_t bytes[6];
	*slot = character - font->first;
	if (*slot > font->span) {
		*slot = font->fallback;
	}
	windows_far_read(call,
					 far_add(font->base, font->table + *slot * font->entry),
					 bytes, font->entry);
	*offset = font->entry == 4 ? get_word(bytes + 2) : get_dword(bytes + 2);
	return get_word(bytes);
}

uint32_t windows_get_char_width(Call* call) {
	const unsigned int first = windows_arg_word(call, 18) & 0xFF;
	const unsigned int last = windows_arg_word(call, 16) & 0xFF;
	const Far out = windows_arg_far(call, 20);
	Font font;
	if (last < first || !load_font(call, windows_arg_far(call, 12), &font)) {
		return 0;
	}
	for (unsigned int i = first; i <= last; i++) {
		unsigned int slot = 0;
		uint32_t offset = 0;
		const uint16_t width = (uint16_t)glyph(call, &font, i, &slot, &offset);
		windows_far_write(call, far_add(out, (i - first) * 2), &width,
						  sizeof(width));
	}
	return 1;
}

static void draw_glyph(Call* call, const Drawing* job, Source* source,
					   Rect limit, Far bits, Rect box, int width) {
	const uint32_t size =
		(uint32_t)((width + 7) >> 3) * (uint32_t)source->surface.across;
	source->x = -box.left;
	source->y = -box.top;
	source->surface.width = width;
	if (box.right - box.left <= CHUNK && size <= WINDOWS_SCRATCH &&
		windows_clip(&box, limit) &&
		windows_far_read(call, bits, call->windows->scratch, size)) {
		windows_draw(call, job, &box, 1);
	}
}

static uint32_t draw_text(Call* call, unsigned int extended) {
	enum { OPAQUE_BOX = 2, CLIPPED = 4, BREAK_ERROR = 16 };
	const int asked = windows_arg_int(call, 16 + extended);
	const int x = windows_arg_int(call, 28 + extended);
	const int y = windows_arg_int(call, 26 + extended);
	const Far string = windows_arg_far(call, 18 + extended);
	const Far mode_far = windows_arg_far(call, 8 + extended);
	const Far widths = extended ? windows_arg_far(call, 10) : (Far){0};
	const Far box_far = extended ? windows_arg_far(call, 6) : (Far){0};
	const unsigned int options = extended ? windows_arg_word(call, 4) : 0;
	const bool measure = asked < 0;
	const int count = measure ? -asked : asked;
	Surface target;
	Font font;
	DrawMode mode;
	if (!windows_pdevice(call, windows_arg_far(call, 30 + extended), &target) ||
		!load_font(call, windows_arg_far(call, 12 + extended), &font)) {
		return FAILED;
	}
	windows_load_mode(call, mode_far, &mode);
	Rect limit = surface_rect(&target);
	bool visible =
		!measure &&
		windows_clip_to(call, &limit, windows_arg_far(call, 22 + extended));
	if (!measure && !visible) {
		return 0;
	}
	const bool opaque = mode.mode == MODE_OPAQUE;
	Source source = {0};
	Drawing job = {0};
	Pixel paper = BLACK;
	if (visible) {
		const Pixel ink =
			windows_translated_color(call->windows, &target, mode.text);
		paper =
			windows_translated_color(call->windows, &target, mode.background);
		source = (Source){.read = windows_tone_row,
						  .surface = {.format = &WINDOWS_BITS,
									  .mono = true,
									  .origin = call->windows->scratch,
									  .across = font.height,
									  .down = 1},
						  .set = opaque ? ink : ALL,
						  .clear = opaque ? paper : BLACK};
		job = (Drawing){.target = &target,
						.source = &source,
						.ink = ink,
						.rop = opaque ? ROP_SRCCOPY : ROP_STENCIL};
		windows_exclude_cursor(call, &target, limit);
	}
	if (visible && options & (OPAQUE_BOX | CLIPPED) && !far_is_null(box_far)) {
		Rect box = limit;
		const bool some = windows_clip_to(call, &box, box_far);
		if (some && options & OPAQUE_BOX &&
			windows_probe_bits(call, &target, box, true)) {
			windows_flood(call, &target, box, paper);
		}
		if (options & CLIPPED) {
			limit = box;
			visible = some;
		}
	}
	int pen = x;
	int right = x;
	int error = mode.break_error;
	for (int i = 0; i < count && call->status == STATUS_DONE; i++) {
		uint8_t character = 0;
		int16_t given = 0;
		unsigned int slot = 0;
		uint32_t offset = 0;
		windows_far_read(call, far_add(string, (uint32_t)i), &character, 1);
		const int width = glyph(call, &font, character, &slot, &offset);
		int advance = width;
		if (!far_is_null(widths)) {
			windows_far_read(call, far_add(widths, (uint32_t)i * 2), &given,
							 sizeof(given));
			advance = given;
		}
		advance += mode.char_extra;
		if (mode.total_break_extra != 0 && slot == font.gap) {
			advance += mode.break_extra;
			error -= mode.break_remainder;
			if (error <= 0) {
				error += mode.break_count;
				advance++;
			}
		}
		if (advance < 0 && i + 1 < count) {
			advance = 0;
		}
		if (visible && call->status == STATUS_DONE) {
			int cell = opaque && advance > width ? advance : width;
			Rect gap = {pen + width, y, pen + cell, y + font.height};
			if (cell > CHUNK && windows_clip(&gap, limit)) {
				windows_flood(call, &target, gap, paper);
			}
			cell = cell > CHUNK ? width : cell;
			draw_glyph(call, &job, &source, limit, far_add(font.base, offset),
					   (Rect){pen, y, pen + cell, y + font.height}, width);
		}
		pen += advance;
		right = pen > right ? pen : right;
	}
	if (!measure) {
		return 0;
	}
	if (mode.total_break_extra != 0) {
		const uint16_t rest = (uint16_t)error;
		windows_far_write(call, far_add(mode_far, BREAK_ERROR), &rest,
						  sizeof(rest));
	}
	return (uint32_t)font.height << 16 | ((uint32_t)(right - x) & 0xFFFF);
}

uint32_t windows_ext_text_out(Call* call) { return draw_text(call, 10); }

uint32_t windows_str_blt(Call* call) { return draw_text(call, 0); }
