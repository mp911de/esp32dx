#include "windows-internal.h"

void windows_mark(WindowsDisplay* windows, Rect box) {
	Rect* change = &windows->change;
	if (!windows->changed) {
		*change = box;
		windows->changed = true;
		return;
	}
	change->left = box.left < change->left ? box.left : change->left;
	change->top = box.top < change->top ? box.top : change->top;
	change->right = box.right > change->right ? box.right : change->right;
	change->bottom = box.bottom > change->bottom ? box.bottom : change->bottom;
}

void windows_plain_row(Call* call, const Source* source, int x, int y,
					   int count, Pixel* pixels) {
	windows_read_pixels(call, &source->surface, x, y, count, pixels);
}

void windows_tone_row(Call* call, const Source* source, int x, int y, int count,
					  Pixel* pixels) {
	windows_read_pixels(call, &source->surface, x, y, count, pixels);
	for (int i = 0; i < count; i++) {
		pixels[i] = pixels[i] ? source->set : source->clear;
	}
}

static void key_row(Call* call, const Source* source, int x, int y, int count,
					Pixel* pixels) {
	windows_read_pixels(call, &source->surface, x, y, count, pixels);
	for (int i = 0; i < count; i++) {
		pixels[i] = pixels[i] == source->set ? ALL : BLACK;
	}
}

static void shift_row(Call* call, const Source* source, int x, int y, int count,
					  Pixel* pixels) {
	const uint8_t* shift = source->with;
	windows_read_pixels(call, &source->surface, x, y, count, pixels);
	for (int i = 0; i < count; i++) {
		pixels[i] = shift[pixels[i]];
	}
}

Source windows_source(const WindowsDisplay* windows, const Surface* surface,
					  const Surface* target, const DrawMode* mode) {
	Source source = {.read = windows_plain_row, .surface = *surface};
	if (surface->mono && !target->mono) {
		source.read = windows_tone_row;
		source.set =
			windows_translated_color(windows, target, mode->background);
		source.clear = windows_translated_color(windows, target, mode->text);
	} else if (!surface->mono && target->mono) {
		source.read = key_row;
		source.set =
			windows_translated_color(windows, surface, mode->background);
	} else if (!surface->mono) {
		source.with =
			windows_palette_translate(windows, surface->screen, target->screen);
		source.read = source.with != NULL ? shift_row : windows_plain_row;
	}
	return source;
}

static void fill(Pixel* pixels, Pixel ink, int count) {
	for (int i = 0; i < count; i++) {
		pixels[i] = ink;
	}
}

static bool steady(const Drawing* job) {
	return job->brush == NULL ||
		   (job->brush->style == BRUSH_SOLID && !job->target->mono);
}

static void paint(const WindowsDisplay* windows, const Drawing* job, int x,
				  int y, int count, Pixel* pixels) {
	const Surface* target = job->target;
	const PhysicalBrush* brush = job->brush;
	Pixel line[8];
	if (brush == NULL) {
		fill(pixels, job->ink, count);
		return;
	}
	const Format* format = windows->depth->brush;
	const uint8_t* shift =
		windows_palette_translate(windows, false, target->screen);
	const bool solid = brush->style == BRUSH_SOLID;
	const int used = solid ? 1 : 8;
	if (target->mono || brush->style == BRUSH_MONO_PATTERN) {
		const Pixel set = target->mono
							  ? ALL
							  : windows_translated_color(windows, target,
														 job->mode->background);
		const Pixel clear =
			target->mono
				? BLACK
				: windows_translated_color(windows, target, job->mode->text);
		for (int i = 0; i < count; i++) {
			pixels[i] =
				brush->mono[y & 7] & 0x80 >> ((x + i) & 7) ? set : clear;
		}
		return;
	}
	format->read(brush->color + (solid ? 0 : (y & 7) * format->bits), 0, 1,
				 used, line);
	for (int i = 0; shift != NULL && i < used; i++) {
		line[i] = shift[line[i]];
	}
	if (solid) {
		fill(pixels, line[0], count);
		return;
	}
	for (int i = 0; i < count; i++) {
		pixels[i] = line[(x + i) & 7];
	}
}

static void mix(unsigned int rop, Pixel* target, const Pixel* source,
				const Pixel* pattern, int count) {
	Pixel term[8];
	if (rop == ROP_BLACKNESS || rop == ROP_WHITENESS) {
		memset(target, (int)rop, (size_t)count * sizeof(Pixel));
		return;
	}
	for (unsigned int i = 0; i < 8; i++) {
		term[i] = rop >> i & 1 ? ALL : 0;
	}
	for (unsigned int bit = 1; bit < 8; bit <<= 1) {
		for (unsigned int i = 0; i < 8; i++) {
			term[i] ^= i & bit ? term[i ^ bit] : 0;
		}
	}
	for (int i = 0; i < count; i++) {
		const Pixel d = target[i];
		const Pixel s = source[i];
		const Pixel p = pattern[i];
		target[i] =
			term[0] ^ (d & term[1]) ^ (s & (term[2] ^ (d & term[3]))) ^
			(p & (term[4] ^ (d & term[5]) ^ (s & (term[6] ^ (d & term[7])))));
	}
}

static bool overlapping(const Surface* target, const Surface* source) {
	return target->origin == source->origin &&
		   (target->origin != NULL ||
			(target->bits.selector == source->bits.selector &&
			 target->bits.offset == source->bits.offset));
}

static void mix_rows(Call* call, const Drawing* job, bool plain,
					 const Rect* pieces, int count) {
	const Surface* target = job->target;
	const Source* source = job->source;
	const unsigned int rop = job->rop;
	const bool reads = ((rop >> 1 ^ rop) & 0x55) != 0;
	const bool patterned = uses_pattern(rop);
	const bool constant = patterned && steady(job);
	const bool same = source != NULL && overlapping(target, &source->surface);
	Pixel from[CHUNK];
	Pixel pattern[CHUNK];
	Pixel pixels[CHUNK];
	int painted = 0;
	if (!reads && rop != ROP_SRCCOPY && rop != ROP_PATCOPY) {
		memset(pixels, 0, sizeof(pixels));
	}
	for (int i = 0; i < count; i++) {
		const Rect box = pieces[i];
		const int width = box.right - box.left;
		const int height = box.bottom - box.top;
		const bool upward = same && source->y < 0;
		const bool leftward = same && source->y == 0 && source->x < 0;
		const int step =
			plain && (target->origin != NULL || source->surface.origin != NULL)
				? width
				: CHUNK;
		for (int line = 0; line < height && call->status == STATUS_DONE;
			 line++) {
			const int y = upward ? box.bottom - 1 - line : box.top + line;
			for (int done = 0; done < width; done += step) {
				const int run = width - done < step ? width - done : step;
				const int x =
					leftward ? box.right - done - run : box.left + done;
				if (plain) {
					windows_copy(call, target, x, y, &source->surface,
								 x + source->x, y + source->y, run);
					continue;
				}
				if (source != NULL) {
					source->read(call, source, x + source->x, y + source->y,
								 run, from);
				}
				if (patterned && (!constant || run > painted)) {
					paint(call->windows, job, x, y, run, pattern);
					painted = run;
				}
				if (reads) {
					windows_read_pixels(call, target, x, y, run, pixels);
				}
				const Pixel* drawn = rop == ROP_SRCCOPY ? from : pattern;
				if (rop != ROP_SRCCOPY && rop != ROP_PATCOPY) {
					mix(rop, pixels, source != NULL ? from : pixels,
						patterned ? pattern : pixels, run);
					drawn = pixels;
				}
				windows_write_pixels(call, target, x, y, run, drawn);
			}
		}
	}
}

static FramebufferRect rect_to_framebuffer(Rect box) {
	return (FramebufferRect){(unsigned int)box.left, (unsigned int)box.top,
							 (unsigned int)(box.right - box.left),
							 (unsigned int)(box.bottom - box.top)};
}

static bool move_canvas(const Call* call, const Drawing* job, Rect box) {
	Framebuffer* framebuffer = call->machine->video.framebuffer;
	const Surface* target = job->target;
	if (framebuffer->move == NULL || box.right <= box.left ||
		box.bottom <= box.top || target->format->bits != 16 ||
		target->origin != call->windows->cells ||
		job->source->surface.origin != target->origin) {
		return false;
	}
	framebuffer->move(framebuffer, rect_to_framebuffer(box), job->source->x,
					  job->source->y);
	return true;
}

static void move_rows(const Call* call, const Drawing* job, const Rect* pieces,
					  int count) {
	const Surface* target = job->target;
	const Source* source = job->source;
	const bool upward = source->y < 0;
	for (int i = 0; i < count; i++) {
		const Rect box = pieces[i];
		if (move_canvas(call, job, box)) {
			continue;
		}
		const size_t size =
			(size_t)(box.right - box.left) * (size_t)target->format->bits / 8;
		for (int line = box.top; line < box.bottom; line++) {
			const int y = upward ? box.bottom - 1 - (line - box.top) : line;
			memmove(
				cells_at(target, box.left, y),
				cells_at(&source->surface, box.left + source->x, y + source->y),
				size);
		}
	}
}

static Pixel cell_of(const Format* format, Pixel pixel) {
	alignas(Pixel) uint8_t cell[sizeof(Pixel)] = {0};
	format->write(cell, 0, 1, 1, &pixel);
	return get_dword(cell);
}

static bool job_is_solid_fill(const Drawing* job) {
	return job->rop == ROP_BLACKNESS || job->rop == ROP_WHITENESS ||
		   (job->rop == ROP_PATCOPY && steady(job));
}

static bool panel_fill_rect(const Call* call, const Drawing* job, Rect box) {
	Framebuffer* framebuffer = call->machine->video.framebuffer;
	if (framebuffer->fill_rect == NULL || box.right <= box.left ||
		box.bottom <= box.top) {
		return false;
	}
	Pixel pixel = job->rop == ROP_WHITENESS ? ALL : 0;
	if (job->rop == ROP_PATCOPY) {
		paint(call->windows, job, box.left, box.top, 1, &pixel);
	}
	return framebuffer->fill_rect(
		framebuffer, rect_to_framebuffer(box),
		(uint16_t)cell_of(job->target->format, pixel));
}

typedef struct {
	Call* call;
	const Source* source;
	int x;
	int y;
} Blit;

static void blit_read_row(void* context, unsigned int x, unsigned int y,
						  unsigned int count, void* pixels) {
	const Blit* from = context;
	windows_read_cells(from->call, &from->source->surface, from->x + (int)x,
					   from->y + (int)y, (int)count, pixels);
}

static bool job_is_bitmap_blit(const Call* call, const Drawing* job) {
	const Source* source = job->source;
	const Format* bitmap = call->windows->depth->bitmap;
	return job->rop == ROP_SRCCOPY && source->read == windows_plain_row &&
		   source->surface.origin == NULL && source->surface.format == bitmap &&
		   bitmap->bits >= 16;
}

static bool panel_blit_rect(Call* call, const Drawing* job, Rect box) {
	Framebuffer* framebuffer = call->machine->video.framebuffer;
	const Source* source = job->source;
	Blit from = {call, source, box.left + source->x, box.top + source->y};
	return framebuffer->blit_rect != NULL && box.right > box.left &&
		   box.bottom > box.top &&
		   framebuffer->blit_rect(framebuffer, rect_to_framebuffer(box),
								  blit_read_row, &from,
								  source->surface.format->bits == 24);
}

static void tile_rows(Call* call, const Drawing* job, const Rect* pieces,
					  int count) {
	alignas(Pixel) uint8_t tile[CHUNK * sizeof(uint16_t)];
	const Surface* target = job->target;
	const size_t unit = (size_t)target->format->bits;
	const bool solid = steady(job);
	size_t ready = 0;
	for (int i = 0; i < count; i++) {
		const Rect box = pieces[i];
		const size_t size = (size_t)(box.right - box.left) * unit / 8;
		const size_t span = size < CHUNK / 8 * unit ? size : CHUNK / 8 * unit;
		for (int y = box.top; y < box.bottom; y++) {
			uint8_t* cells = cells_at(target, box.left, y);
			if (ready == 0 || !solid) {
				Pixel pixels[8];
				paint(call->windows, job, box.left, y, 8, pixels);
				target->format->write(tile, 0, 1, 8, pixels);
				ready = unit;
			}
			for (; ready < span; ready *= 2) {
				memcpy(tile + ready, tile, ready);
			}
			for (size_t done = 0; done < size; done += span) {
				memcpy(cells + done, tile,
					   size - done < span ? size - done : span);
			}
		}
	}
}

[[gnu::always_inline]] static inline void put_cell(void* cells, ptrdiff_t at,
												   int bits, Pixel cell) {
	if (bits == 8) {
		((uint8_t*)cells)[at] = (uint8_t)cell;
	} else if (bits == 16) {
		((uint16_t*)cells)[at] = (uint16_t)cell;
	} else {
		((Pixel*)cells)[at] = cell;
	}
}

[[gnu::always_inline]] static inline void ink_row(void* cells, ptrdiff_t across,
												  int bits, const uint8_t* mask,
												  ptrdiff_t step, int first,
												  int width, int count,
												  bool opaque, Pixel paper,
												  Pixel ink) {
	for (int i = 0; i < count; i++) {
		const int at = first + i;
		if (at < width && mask[(at >> 3) * step] & 0x80 >> (at & 7)) {
			put_cell(cells, i * across, bits, ink);
		} else if (opaque) {
			put_cell(cells, i * across, bits, paper);
		}
	}
}

static void stencil_rows(Call* call, const Drawing* job, const Rect* pieces,
						 int count) {
	const Surface* target = job->target;
	const Source* source = job->source;
	const Surface* mask = &source->surface;
	const bool opaque = job->rop == ROP_SRCCOPY;
	Pixel ink = opaque ? source->set : job->ink;
	Pixel paper = source->clear;
	if (target->origin != NULL) {
		ink = cell_of(target->format, ink);
		paper = cell_of(target->format, paper);
	}
	for (int i = 0; i < count; i++) {
		const Rect box = pieces[i];
		const int first = box.left + source->x;
		const int width = box.right - box.left;
		for (int y = box.top; y < box.bottom; y++) {
			const uint8_t* bits = cells_at(mask, 0, y + source->y);
			if (target->origin == NULL) {
				Pixel pixels[CHUNK];
				if (!opaque) {
					windows_read_pixels(call, target, box.left, y, width,
										pixels);
				}
				ink_row(pixels, 1, 32, bits, mask->across, first, mask->width,
						width, opaque, paper, ink);
				windows_write_pixels(call, target, box.left, y, width, pixels);
				continue;
			}
			uint8_t* cells = cells_at(target, box.left, y);
			if (target->format->bits == 8) {
				ink_row(cells, target->across, 8, bits, mask->across, first,
						mask->width, width, opaque, paper, ink);
			} else {
				ink_row(cells, target->across, 16, bits, mask->across, first,
						mask->width, width, opaque, paper, ink);
			}
		}
	}
}

static bool copies(const Surface* target, const Source* source) {
	const Surface* surface = &source->surface;
	return source->read == windows_plain_row &&
		   surface->format == target->format && target->format->bits >= 8 &&
		   ((surface->across == 1 && target->across == 1) ||
			(surface->origin != NULL && target->origin != NULL &&
			 surface->origin != target->origin));
}

static bool shifts(const Surface* target, const Source* source) {
	return source->read == windows_plain_row && target->origin != NULL &&
		   source->surface.origin == target->origin &&
		   source->surface.format == target->format;
}

void windows_draw(Call* call, const Drawing* job, const Rect* pieces,
				  int count) {
	const Surface* target = job->target;
	const Source* source = job->source;
	const bool copy = job->rop == ROP_SRCCOPY;
	const bool plain = copy && copies(target, source);
	if (call->status != STATUS_DONE) {
		return;
	}
	const bool turned = target->across != 1 && target->origin != NULL &&
						target->origin == call->windows->cells;
	const bool solid_fill = turned && job_is_solid_fill(job);
	const bool bitmap_blit =
		turned && source != NULL && job_is_bitmap_blit(call, job);
	if (solid_fill || bitmap_blit) {
		for (int i = 0; i < count; i++) {
			if (!(solid_fill ? panel_fill_rect(call, job, pieces[i])
							 : panel_blit_rect(call, job, pieces[i]))) {
				mix_rows(call, job, false, &pieces[i], 1);
			}
		}
	} else if (job->rop == ROP_PATCOPY && target->origin != NULL &&
			   target->across == 1) {
		tile_rows(call, job, pieces, count);
	} else if (plain && target->origin != NULL && target->across == 1 &&
			   source->surface.origin != NULL && source->surface.across == 1) {
		move_rows(call, job, pieces, count);
	} else if (source != NULL && source->read == windows_tone_row &&
			   source->surface.origin != NULL &&
			   (copy || job->rop == ROP_STENCIL)) {
		stencil_rows(call, job, pieces, count);
	} else if (copy && shifts(target, source)) {
		for (int i = 0; i < count; i++) {
			if (!move_canvas(call, job, pieces[i])) {
				mix_rows(call, job, false, &pieces[i], 1);
			}
		}
	} else {
		mix_rows(call, job, plain, pieces, count);
	}
	for (int i = 0; i < count && target->origin != NULL &&
					target->origin == call->windows->cells;
		 i++) {
		windows_mark(call->windows, pieces[i]);
	}
}

void windows_flood(Call* call, const Surface* target, Rect box, Pixel ink) {
	const Drawing job = {.target = target, .ink = ink, .rop = ROP_PATCOPY};
	windows_draw(call, &job, &box, 1);
}
