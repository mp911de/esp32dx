#include "windows-internal.h"

typedef struct {
	Far info;
	Far colors;
	Surface image;
	unsigned int compression;
} Dib;

static const Format* packed(unsigned int bits) {
	return bits == 1    ? &WINDOWS_BITS
		   : bits == 4  ? &WINDOWS_NIBBLES
		   : bits == 8  ? &WINDOWS_BYTES
		   : bits == 24 ? &WINDOWS_TRIPLES
						: NULL;
}

static bool load_dib(Call* call, Far info, Far bits, bool mapped, Dib* dib) {
	uint8_t bytes[36];
	if (!windows_far_read(call, info, bytes, sizeof(bytes))) {
		return false;
	}
	const uint32_t width = get_dword(bytes + 4);
	const uint32_t used = get_dword(bytes + 32);
	const unsigned int depth = get_word(bytes + 14);
	*dib = (Dib){.info = info,
				 .colors = far_add(info, get_dword(bytes)),
				 .image = {.format = packed(depth),
						   .width = (int)width,
						   .height = (int)get_dword(bytes + 8),
						   .pitch = ((width * depth + 31) >> 5) << 2,
						   .across = 1,
						   .bits = bits},
				 .compression = get_dword(bytes + 16)};
	if (dib->image.format == NULL) {
		call->status = STATUS_LOST;
		return false;
	}
	return !mapped || depth == 24 ||
		   windows_color_table(
			   call, dib->colors,
			   used != 0 && used < 1u << depth ? used : 1u << depth);
}

static Surface upright(const Surface* image, int bottom) {
	Surface surface = *image;
	surface.bits = far_add(surface.bits, (uint32_t)bottom * surface.pitch);
	surface.pitch = 0 - surface.pitch;
	return surface;
}

static void unpack(Call* call, const Surface* target, Rect limit,
				   const Dib* dib, int left, int bottom, int scans) {
	enum { END_OF_LINE, END, MOVE };
	enum { RLE4 = 2 };
	const bool nibbles = dib->compression == RLE4;
	uint8_t bytes[CHUNK];
	Source source = {
		.read = windows_color_table_row,
		.surface = {.format = nibbles ? &WINDOWS_NIBBLES : &WINDOWS_BYTES,
					.origin = bytes,
					.across = 1},
		.target = target};
	const Drawing job = {
		.target = target, .source = &source, .rop = ROP_SRCCOPY};
	Far bits = dib->image.bits;
	int x = left;
	int y = bottom;
	while (y > bottom - scans && call->status == STATUS_DONE) {
		uint8_t pair[2];
		windows_far_read(call, bits, pair, sizeof(pair));
		bits.offset += 2;
		int count = pair[0];
		if (count == 0 && pair[1] == END_OF_LINE) {
			x = left;
			y--;
			continue;
		}
		if (count == 0 && pair[1] == END) {
			return;
		}
		if (count == 0 && pair[1] == MOVE) {
			windows_far_read(call, bits, pair, sizeof(pair));
			bits.offset += 2;
			x += pair[0];
			y -= pair[1];
			continue;
		}
		if (count == 0) {
			count = pair[1];
			const uint32_t size =
				nibbles ? ((uint32_t)count + 1) >> 1 : (uint32_t)count;
			windows_far_read(call, bits, bytes, size);
			bits.offset += (size + 1) & ~1u;
		} else {
			memset(bytes, pair[1], sizeof(bytes));
		}
		Rect box = {x, y, x + count, y + 1};
		source.x = -x;
		if (windows_clip(&box, limit)) {
			windows_draw(call, &job, &box, 1);
		}
		x += count;
	}
}

static void dib_draw(Call* call, const Surface* target, Rect limit,
					 const Dib* dib, int left, int bottom, int scans) {
	const Source source = {.read = windows_color_table_row,
						   .surface = upright(&dib->image, bottom),
						   .x = -left,
						   .target = target};
	const Drawing job = {
		.target = target, .source = &source, .rop = ROP_SRCCOPY};
	Rect box = {left, bottom - scans + 1, left + dib->image.width, bottom + 1};
	if (dib->compression != 0) {
		unpack(call, target, limit, dib, left, bottom, scans);
	} else if (windows_clip(&box, limit)) {
		windows_draw(call, &job, &box, 1);
	}
}

static void dib_read(Call* call, const Surface* bitmap, const Dib* dib,
					 Far translate, int bottom, int scans) {
	const int depth = dib->image.format->bits;
	const Surface image = upright(&dib->image, bottom);
	const Source source = {
		.read = windows_dib_row,
		.surface = *bitmap,
		.target = &image,
		.with = windows_dib_translate(call, bitmap->mono, (unsigned int)depth,
									  translate, dib->info, dib->colors)};
	const Drawing job = {
		.target = &image, .source = &source, .rop = ROP_SRCCOPY};
	const Drawing blank = {.target = &image, .rop = ROP_BLACKNESS};
	Rect box = {0, bottom - scans + 1, image.width, bottom + 1};
	if (!windows_clip(&box, surface_rect(bitmap))) {
		return;
	}
	windows_draw(call, &job, &box, 1);
	box.left = box.right;
	box.right = (box.right * depth + 7) / 8 * 8 / depth;
	if (box.left < box.right) {
		windows_draw(call, &blank, &box, 1);
	}
}

uint32_t windows_device_bitmap_bits(Call* call) {
	enum { SIZE_IMAGE = 20 };
	const bool get = windows_arg_word(call, 24);
	const int start = windows_arg_word(call, 22);
	const int scans = windows_arg_word(call, 20);
	const Far bits = windows_arg_far(call, 16);
	Surface bitmap;
	Dib dib;
	if (!windows_pdevice(call, windows_arg_far(call, 26), &bitmap) ||
		!load_dib(call, windows_arg_far(call, 12), bits, !get, &dib) ||
		(get && dib.compression != 0)) {
		return 0;
	}
	const int bottom = dib.image.height - 1 - start;
	if (get && far_is_null(bits)) {
		const uint32_t size = dib.image.pitch * (uint32_t)dib.image.height;
		windows_far_write(call, far_add(dib.info, SIZE_IMAGE), &size,
						  sizeof(size));
	} else if (get) {
		dib_read(call, &bitmap, &dib, windows_arg_far(call, 4), bottom, scans);
	} else {
		dib_draw(call, &bitmap, surface_rect(&bitmap), &dib, 0, bottom, scans);
	}
	return (uint32_t)scans;
}

uint32_t windows_dib_to_device(Call* call) {
	const int start = windows_arg_word(call, 26);
	const int scans = windows_arg_word(call, 24);
	Surface target;
	Dib dib;
	if (!windows_pdevice(call, windows_arg_far(call, 32), &target) ||
		!load_dib(call, windows_arg_far(call, 8), windows_arg_far(call, 12),
				  true, &dib)) {
		return 0;
	}
	Rect limit = surface_rect(&target);
	if (!windows_clip_to(call, &limit, windows_arg_far(call, 20))) {
		return 0;
	}
	windows_exclude_cursor(call, &target, limit);
	dib_draw(call, &target, limit, &dib, windows_arg_int(call, 30),
			 windows_arg_int(call, 28) + dib.image.height - 1 - start, scans);
	return (uint32_t)scans;
}
