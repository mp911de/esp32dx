#include "enlarge.h"

#include <string.h>

#include "block-copy.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "port-display.h"

enum {
	TILE = 16,
	COLUMNS = 640 / TILE,
	ROWS = 480 / TILE,
	STRIP_ROWS = 480,
	BLOCK_LINE = 1216,
	BLOCK_LINES = 6,
	BLOCK_ALIGNMENT = 64,
	STRIP_BYTES = TILE * STRIP_ROWS * 2,
	BLOCK_BYTES = BLOCK_LINE * BLOCK_LINES * 2
};

typedef struct {
	unsigned int columns;
	unsigned int built;
	unsigned int shown;
} Steps;

typedef struct {
	const uint16_t* frame;
	uint64_t tiles[COLUMNS][ROWS];
} EnlargedFrame;

_Static_assert(BLOCK_BYTES == DISPLAY_PORT_BLOCK_BYTES &&
				   STRIP_BYTES == DISPLAY_PORT_STRIP_BYTES,
			   "the internal account counts the blocks and the strip");
_Static_assert(REPEAT_LIST_BYTES <= STRIP_BYTES + 2 * BLOCK_BYTES &&
				   STRIP_BYTES % REPEAT_ITEM_BYTES == 0 &&
				   BLOCK_BYTES % REPEAT_ITEM_BYTES == 0,
			   "the strip and the blocks hold the pixel repeat lists");

static EXT_RAM_BSS_ATTR EnlargedFrame enlarged[DISPLAY_PORT_FRAMES];
static uint16_t* strip;
static uint16_t* blocks[2];

static EnlargedFrame* enlarged_frame(const uint16_t* frame) {
	for (unsigned int i = 0; i < DISPLAY_PORT_FRAMES; i++) {
		if (enlarged[i].frame == frame) {
			return &enlarged[i];
		}
	}
	return NULL;
}

void enlarge_forget(const uint16_t* frame) {
	EnlargedFrame* known = enlarged_frame(frame);
	if (known != NULL) {
		known->frame = NULL;
	}
}

static uint64_t tile_sum(const uint16_t* pixels, size_t stride,
						 unsigned int rows) {
	uint32_t a = 0x811c9dc5U;
	uint32_t b = 0x9e3779b9U;
	for (unsigned int y = 0; y < rows; y++) {
		for (unsigned int x = 0; x < TILE; x += 2) {
			uint32_t pair = 0;
			memcpy(&pair, pixels + x, sizeof(pair));
			a = (a ^ pair) * 0x01000193U;
			b = ((b << 7) | (b >> 25)) + pair;
			b *= 0x85ebca6bU;
		}
		pixels += stride;
	}
	return (uint64_t)a << 32 | b;
}

static uint16_t blend(uint16_t a, uint16_t b) {
	return (uint16_t)((a & b) + (((a ^ b) & 0xf7deU) >> 1));
}

static Steps enlarge_steps(const DisplayPlacement* placement) {
	return display_half_steps(placement)
			   ? (Steps){.columns = 2, .built = 3, .shown = 5}
			   : (Steps){.columns = 1,
						 .built = 1,
						 .shown = placement->scale_x / 16U};
}

static unsigned int built_line(const DisplayPlacement* placement,
							   unsigned int shown) {
	static const uint8_t half[] = {0, 0, 1, 2, 2};
	return display_half_steps(placement) ? half[shown] : 0;
}

static void build_half(const uint16_t* above, const uint16_t* below,
					   ptrdiff_t next, unsigned int height, uint16_t* to,
					   size_t line) {
	uint16_t* middle = to + line;
	uint16_t* last = middle + line;
	for (unsigned int y = 0; y < height; y += 2) {
		const uint16_t a = above[0];
		const uint16_t b = above[next];
		const uint16_t c = below[0];
		const uint16_t d = below[next];
		const uint16_t ab = blend(a, b);
		const uint16_t cd = blend(c, d);
		const uint16_t ac = blend(a, c);
		const uint16_t bd = blend(b, d);
		to[0] = to[1] = a;
		to[2] = ab;
		to[3] = to[4] = b;
		middle[0] = middle[1] = ac;
		middle[2] = blend(ab, cd);
		middle[3] = middle[4] = bd;
		last[0] = last[1] = c;
		last[2] = cd;
		last[3] = last[4] = d;
		to += 5;
		middle += 5;
		last += 5;
		above += 2 * next;
		below += 2 * next;
	}
}

static void build_lines(const DisplayPlacement* placement,
						const uint16_t* picture, size_t stride,
						DisplaySize size, uint16_t* lines, size_t line) {
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const ptrdiff_t next = clockwise ? -(ptrdiff_t)stride : (ptrdiff_t)stride;
	const uint16_t* start =
		clockwise ? picture + (size.height - 1U) * stride : picture;
	if (display_half_steps(placement)) {
		for (unsigned int x = 0; x < size.width; x += 2) {
			const unsigned int column = clockwise ? x : size.width - 2U - x;
			const uint16_t* pair = start + column;
			build_half(pair + (clockwise ? 0 : 1), pair + (clockwise ? 1 : 0),
					   next, size.height, lines, line);
			lines += 3 * line;
		}
		return;
	}
	const unsigned int down = placement->scale_y / 16U;
	for (unsigned int x = 0; x < size.width; x++) {
		const uint16_t* from = start + (clockwise ? x : size.width - 1U - x);
		uint16_t* to = lines;
		for (unsigned int y = 0; y < size.height; y++) {
			const uint16_t pixel = *from;
			for (unsigned int i = 0; i < down; i++) {
				*to++ = pixel;
			}
			from += next;
		}
		lines += line;
	}
}

static esp_err_t write_back(void* pixels, size_t bytes) {
	return esp_cache_msync(pixels, bytes,
						   ESP_CACHE_MSYNC_FLAG_DIR_C2M |
							   ESP_CACHE_MSYNC_FLAG_INVALIDATE |
							   ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

static esp_err_t fetch_strip(const FramebufferView* view, unsigned int height,
							 unsigned int x) {
	const BlockCopy column = {.from = view->pixels + x,
							  .from_stride = view->stride,
							  .to = strip,
							  .to_stride = TILE,
							  .width = TILE,
							  .height = height};
	const esp_err_t result = block_copy_start(&column, 1);
	if (result != ESP_OK) {
		return result;
	}
	return block_copy_wait(BLOCK_COPY_TIMEOUT_MS)
			   ? esp_cache_msync(strip, STRIP_BYTES,
								 ESP_CACHE_MSYNC_FLAG_DIR_M2C)
			   : ESP_ERR_TIMEOUT;
}

static esp_err_t enlarge_part(const DisplayPlacement* placement,
							  const DisplayPart* part, uint16_t* frame) {
	static unsigned int block;
	const DisplayRect area = part->picture;
	const Steps steps = enlarge_steps(placement);
	const size_t line = placement->output.width;
	const unsigned int step = BLOCK_LINES / steps.built * steps.columns;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const uint16_t* top = strip + area.y * TILE;
	uint16_t* to = frame + part->y * line;
	esp_err_t result = write_back(
		to, area.width / steps.columns * steps.shown * line * sizeof(*to));
	for (unsigned int done = 0; result == ESP_OK && done < area.width;
		 done += step) {
		const unsigned int columns =
			area.width - done < step ? area.width - done : step;
		const unsigned int groups = columns / steps.columns;
		block = 1U - block;
		build_lines(placement,
					top + (clockwise ? done : area.width - done - columns),
					TILE, (DisplaySize){columns, area.height}, blocks[block],
					BLOCK_LINE);
		result = write_back(blocks[block], BLOCK_BYTES);
		if (result != ESP_OK) {
			return result;
		}
		BlockCopy copies[BLOCK_COPIES];
		for (unsigned int i = 0; i < steps.shown; i++) {
			copies[i] = (BlockCopy){
				.from = blocks[block] +
						(size_t)BLOCK_LINE * built_line(placement, i),
				.from_stride = BLOCK_LINE * steps.built,
				.to = to + i * line + part->x,
				.to_stride = line * steps.shown,
				.width = area.height * placement->scale_y / 16U,
				.height = groups};
		}
		result = block_copy_start(copies, steps.shown);
		to += groups * steps.shown * line;
	}
	return result;
}

static DisplayPart tile_part(const DisplayPlacement* placement, unsigned int x,
							 unsigned int y, unsigned int height) {
	const DisplaySize picture = placement->picture;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	return (DisplayPart){
		.picture = {.x = x, .y = y, .width = TILE, .height = height},
		.x = placement->x + (clockwise ? picture.height - y - height : y) *
								placement->scale_y / 16U,
		.y = placement->y + (clockwise ? x : picture.width - x - TILE) *
								placement->scale_x / 16U};
}

static esp_err_t enlarge_column(const DisplayPlacement* placement,
								unsigned int x, bool all, uint64_t* sums,
								uint16_t* frame) {
	const unsigned int height = placement->picture.height;
	unsigned int from = 0;
	for (unsigned int y = 0; y < height; y += TILE) {
		const unsigned int rows = height - y < TILE ? height - y : TILE;
		const uint64_t sum = tile_sum(strip + y * TILE, TILE, rows);
		const bool changed = all || sums[y / TILE] != sum;
		sums[y / TILE] = sum;
		const unsigned int to = changed ? y + rows : y;
		if (from < to && (!changed || to == height)) {
			const DisplayPart part = tile_part(placement, x, from, to - from);
			const esp_err_t result = enlarge_part(placement, &part, frame);
			if (result != ESP_OK) {
				return result;
			}
		}
		if (!changed) {
			from = y + rows;
		}
	}
	return ESP_OK;
}

esp_err_t enlarge(const FramebufferView* view,
				  const DisplayPlacement* placement, bool all,
				  uint16_t* frame) {
	EnlargedFrame* known = enlarged_frame(frame);
	if (known == NULL) {
		all = true;
		known = enlarged_frame(NULL);
	}
	known->frame = NULL;
	const unsigned int width = placement->picture.width;
	const esp_err_t written = esp_cache_msync(
		(void*)(uintptr_t)view->pixels,
		((placement->picture.height - 1U) * view->stride + width) *
			sizeof(*frame),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	if (written != ESP_OK) {
		return written;
	}
	for (unsigned int x = 0; x < width; x += TILE) {
		const esp_err_t fetched =
			fetch_strip(view, placement->picture.height, x);
		if (fetched != ESP_OK) {
			return fetched;
		}
		const esp_err_t result =
			enlarge_column(placement, x, all, known->tiles[x / TILE], frame);
		if (result != ESP_OK) {
			return result;
		}
	}
	if (!block_copy_wait(BLOCK_COPY_TIMEOUT_MS)) {
		return ESP_ERR_TIMEOUT;
	}
	known->frame = frame;
	return ESP_OK;
}

esp_err_t enlarge_open(void) {
	strip = heap_caps_aligned_calloc(BLOCK_ALIGNMENT, TILE * STRIP_ROWS,
									 sizeof(*strip),
									 MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
	for (unsigned int i = 0; i < 2; i++) {
		blocks[i] = heap_caps_aligned_calloc(
			BLOCK_ALIGNMENT, (size_t)BLOCK_LINE * BLOCK_LINES,
			sizeof(*blocks[i]), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
	}
	if (strip == NULL || blocks[0] == NULL || blocks[1] == NULL) {
		return ESP_ERR_NO_MEM;
	}
	return block_copy_open();
}

void enlarge_rooms(RepeatRoom rooms[REPEAT_ROOMS]) {
	rooms[0] = (RepeatRoom){strip, STRIP_BYTES};
	rooms[1] = (RepeatRoom){blocks[0], BLOCK_BYTES};
	rooms[2] = (RepeatRoom){blocks[1], BLOCK_BYTES};
}

void enlarge_close(void) {
	block_copy_close();
	heap_caps_free(strip);
	strip = NULL;
	for (unsigned int i = 0; i < 2; i++) {
		heap_caps_free(blocks[i]);
		blocks[i] = NULL;
	}
}
