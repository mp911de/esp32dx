#include "enlarge.h"

#include <string.h>

#include "block-copy.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "port-display.h"
#include "scale-xespv.h"

enum {
	TILE = 16,
	COLUMNS = 640 / TILE,
	ROWS = 480 / TILE,
	STRIP_ROWS = 480,
	BLOCK_LINE = 1280,
	BLOCK_LINES = 6,
	BLOCK_ALIGNMENT = 64,
	LANES = 8,
	ROOMS = 3,
	PITCH = 32,
	HALF_LINES = 12,
	HALF_SHOWN = 5,
	HALF_ROWS = 240,
	RUNS = 2,
	STRIP_BYTES = TILE * STRIP_ROWS * 2,
	BLOCK_PIXELS = BLOCK_LINE * BLOCK_LINES,
	BLOCK_BYTES = BLOCK_PIXELS * 2
};

typedef struct {
	BlockCopy copies[BLOCK_COPIES];
	unsigned int count;
	unsigned int room;
	size_t used[ROOMS];
} Batch;

typedef struct {
	unsigned int top;
	unsigned int rows;
} Run;

typedef struct {
	const FramebufferView* view;
	const DisplayPlacement* placement;
	uint16_t* frame;
	bool all;
	bool touched;
	uint32_t bands;
	Run runs[RUNS];
	unsigned int count;
} Job;

typedef struct {
	const uint16_t* frame;
	const uint16_t* pixels;
	uint32_t number;
	uint64_t tiles[COLUMNS][ROWS];
} EnlargedFrame;

_Static_assert(TILE - FRAMEBUFFER_BAND_LINES == 0 &&
				   ROWS - FRAMEBUFFER_BANDS <= 0,
			   "a band is one row of tiles");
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
static Batch batch;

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

static uint64_t tile_sum(const uint16_t* pixels, unsigned int rows) {
	uint32_t state[8] __attribute__((aligned(16)));
	uint32_t a = 0x811c9dc5U;
	uint32_t b = 0x9e3779b9U;
	scale_sum(pixels, rows * TILE / LANES, state);
	for (unsigned int i = 0; i < 8; i++) {
		a = (a ^ state[i]) * 0x01000193U;
		b = ((b << 7) | (b >> 25)) + state[i];
		b *= 0x85ebca6bU;
	}
	return (uint64_t)a << 32 | b;
}

static void build_half(bool clockwise, const uint16_t* rows,
					   unsigned int height, uint16_t* lines, size_t pitch) {
	const ptrdiff_t line = (ptrdiff_t)(pitch * sizeof(*lines));
	const ptrdiff_t row = TILE * sizeof(*rows);
	if (clockwise) {
		scale_turn(rows + (size_t)(height - 1U) * TILE, -row, lines, 2 * line,
				   line, height / TILE);
	} else {
		scale_turn(rows, row, lines + (HALF_LINES - 1U) * pitch, -2 * line,
				   -line, height / TILE);
	}
	for (unsigned int i = 0; i < HALF_LINES / 3; i++) {
		scale_blend(lines, lines + 2 * pitch, lines + pitch,
					height / TILE * 5U);
		lines += 3 * pitch;
	}
}

static void build_lines(const DisplayPlacement* placement,
						const uint16_t* picture, size_t stride,
						DisplaySize size, uint16_t* lines, size_t line) {
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const ptrdiff_t next = clockwise ? -(ptrdiff_t)stride : (ptrdiff_t)stride;
	const uint16_t* start =
		clockwise ? picture + (size.height - 1U) * stride : picture;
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

static unsigned int add_fetch(const Job* job, unsigned int x, uint16_t* to,
							  BlockCopy* copies) {
	const FramebufferView* view = job->view;
	for (unsigned int i = 0; i < job->count; i++) {
		const Run* run = &job->runs[i];
		copies[i] =
			(BlockCopy){.from = view->pixels + run->top * view->stride + x,
						.from_stride = view->stride,
						.to = to + (size_t)run->top * TILE,
						.to_stride = TILE,
						.width = TILE,
						.height = run->rows};
	}
	return job->count;
}

static esp_err_t read_fetched(const Job* job, uint16_t* from) {
	esp_err_t result = ESP_OK;
	for (unsigned int i = 0; i < job->count && result == ESP_OK; i++) {
		const Run* run = &job->runs[i];
		result = esp_cache_msync(from + (size_t)run->top * TILE,
								 (size_t)(run->rows + TILE - 1U) / TILE * TILE *
									 TILE * sizeof(*from),
								 ESP_CACHE_MSYNC_FLAG_DIR_M2C);
	}
	return result;
}

static esp_err_t fetch_strip(const Job* job, unsigned int x) {
	BlockCopy columns[RUNS];
	const unsigned int count = add_fetch(job, x, strip, columns);
	const esp_err_t result = block_copy_start(columns, count);
	if (result != ESP_OK) {
		return result;
	}
	return block_copy_wait(BLOCK_COPY_TIMEOUT_MS) ? read_fetched(job, strip)
												  : ESP_ERR_TIMEOUT;
}

static esp_err_t enlarge_part(const DisplayPlacement* placement,
							  const DisplayPart* part, bool touched,
							  uint16_t* frame) {
	static unsigned int block;
	const DisplayRect area = part->picture;
	const unsigned int shown = placement->scale_x / 16U;
	const size_t line = placement->output.width;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const uint16_t* top = strip + area.y * TILE;
	uint16_t* to = frame + part->y * line;
	esp_err_t result =
		touched ? write_back(to, area.width * shown * line * sizeof(*to))
				: ESP_OK;
	for (unsigned int done = 0; result == ESP_OK && done < area.width;
		 done += BLOCK_LINES) {
		const unsigned int columns =
			area.width - done < BLOCK_LINES ? area.width - done : BLOCK_LINES;
		block = 1U - block;
		build_lines(placement,
					top + (clockwise ? done : area.width - done - columns),
					TILE, (DisplaySize){columns, area.height}, blocks[block],
					BLOCK_LINE);
		result = write_back(blocks[block], BLOCK_BYTES);
		if (result != ESP_OK) {
			return result;
		}
		for (unsigned int i = 0; i < shown; i++) {
			batch.copies[i] =
				(BlockCopy){.from = blocks[block],
							.from_stride = BLOCK_LINE,
							.to = to + i * line + part->x,
							.to_stride = line * shown,
							.width = area.height * placement->scale_y / 16U,
							.height = columns};
		}
		result = block_copy_start(batch.copies, shown);
		to += columns * shown * line;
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

static bool tile_changed(const Job* job, unsigned int tile,
						 const uint16_t* pixels, unsigned int rows,
						 uint64_t* sums) {
	if ((job->bands >> tile & 1U) == 0) {
		return false;
	}
	const uint64_t sum = tile_sum(pixels, rows);
	const bool changed = job->all || sums[tile] != sum;
	sums[tile] = sum;
	return changed;
}

static esp_err_t enlarge_column(const Job* job, unsigned int x,
								uint64_t* sums) {
	const DisplayPlacement* placement = job->placement;
	const unsigned int height = placement->picture.height;
	unsigned int from = 0;
	for (unsigned int y = 0; y < height; y += TILE) {
		const unsigned int rows = height - y < TILE ? height - y : TILE;
		const bool changed =
			tile_changed(job, y / TILE, strip + y * TILE, rows, sums);
		const unsigned int to = changed ? y + rows : y;
		if (from < to && (!changed || to == height)) {
			const DisplayPart part = tile_part(placement, x, from, to - from);
			const esp_err_t result =
				enlarge_part(placement, &part, job->touched, job->frame);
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

static uint16_t* room(unsigned int index) {
	return index == 0 ? strip : blocks[index - 1U];
}

static void batch_fetch(const Job* job, unsigned int x, unsigned int strips) {
	for (unsigned int i = 0; i < strips; i++) {
		batch.count +=
			add_fetch(job, x + i * TILE, room(i), &batch.copies[batch.count]);
	}
}

static esp_err_t batch_start(void) {
	esp_err_t result = ESP_OK;
	for (unsigned int i = 0; i < ROOMS && result == ESP_OK; i++) {
		if (batch.used[i] > 0) {
			result = write_back(room(i), batch.used[i] * sizeof(uint16_t));
			batch.used[i] = 0;
		}
	}
	if (result == ESP_OK) {
		result = block_copy_start(batch.copies, batch.count);
	}
	batch.count = 0;
	return result;
}

static esp_err_t batch_room(unsigned int source, size_t pixels,
							uint16_t** lines) {
	const bool full = batch.count + HALF_SHOWN + ROOMS > BLOCK_COPIES;
	if (full || batch.used[batch.room] + pixels > BLOCK_PIXELS) {
		const unsigned int other = ROOMS - source - batch.room;
		if (full || batch.used[other] + pixels > BLOCK_PIXELS) {
			const esp_err_t result = batch_start();
			if (result != ESP_OK) {
				return result;
			}
			if (!block_copy_wait(BLOCK_COPY_TIMEOUT_MS)) {
				return ESP_ERR_TIMEOUT;
			}
		}
		batch.room = other;
	}
	*lines = room(batch.room) + batch.used[batch.room];
	batch.used[batch.room] += pixels;
	return ESP_OK;
}

static esp_err_t batch_part(const Job* job, unsigned int source, unsigned int x,
							unsigned int from, unsigned int height) {
	static const uint8_t built[HALF_SHOWN] = {0, 0, 1, 2, 2};
	const DisplayPlacement* placement = job->placement;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const DisplayPart part = tile_part(placement, x, from, height);
	const size_t line = placement->output.width;
	const size_t shown = (size_t)height * 5U / 2U;
	const size_t pitch = (shown + PITCH - 1U) / PITCH * PITCH;
	for (unsigned int done = 0; done < TILE; done += LANES) {
		uint16_t* lines = NULL;
		const esp_err_t result = batch_room(source, HALF_LINES * pitch, &lines);
		if (result != ESP_OK) {
			return result;
		}
		build_half(clockwise,
				   room(source) + (size_t)from * TILE +
					   (clockwise ? done : TILE - LANES - done),
				   height, lines, pitch);
		uint16_t* to = job->frame +
					   (part.y + (size_t)done / 2U * HALF_SHOWN) * line +
					   part.x;
		for (unsigned int i = 0; i < HALF_SHOWN; i++) {
			batch.copies[batch.count++] =
				(BlockCopy){.from = lines + built[i] * pitch,
							.from_stride = 3U * pitch,
							.to = to + i * line,
							.to_stride = HALF_SHOWN * line,
							.width = shown,
							.height = LANES / 2};
		}
	}
	return ESP_OK;
}

static uint32_t changed_tiles(const Job* job, const uint16_t* pixels,
							  uint64_t* sums) {
	uint32_t changed = 0;
	for (unsigned int i = 0; i < ROWS; i++) {
		if (tile_changed(job, i, pixels, TILE, sums)) {
			changed |= 1U << i;
		}
		pixels += (size_t)TILE * TILE;
	}
	return changed;
}

static esp_err_t enlarge_strip(const Job* job, unsigned int source,
							   unsigned int x, uint32_t changed) {
	const DisplayPart part = tile_part(job->placement, x, 0, STRIP_ROWS);
	const size_t line = job->placement->output.width;
	esp_err_t result = ESP_OK;
	if (job->touched) {
		result = write_back(job->frame + part.y * line,
							TILE / 2U * HALF_SHOWN * line * sizeof(uint16_t));
	}
	batch.room = (source + 1U) % ROOMS;
	unsigned int tile = 0;
	while (tile < ROWS && result == ESP_OK) {
		unsigned int count = 0;
		while (tile + count < ROWS && count < HALF_ROWS / TILE &&
			   (changed >> (tile + count) & 1U) != 0) {
			count++;
		}
		if (count > 0) {
			result = batch_part(job, source, x, tile * TILE, count * TILE);
		}
		tile += count > 0 ? count : 1U;
	}
	return result;
}

static esp_err_t enlarge_half(const Job* job, EnlargedFrame* known) {
	const unsigned int width = job->placement->picture.width;
	unsigned int strips = job->all ? 1U : ROOMS;
	unsigned int x = 0;
	batch = (Batch){0};
	batch_fetch(job, x, strips);
	esp_err_t result = batch_start();
	while (result == ESP_OK && strips > 0) {
		if (!block_copy_wait(BLOCK_COPY_TIMEOUT_MS)) {
			return ESP_ERR_TIMEOUT;
		}
		unsigned int next = ROOMS;
		for (unsigned int i = 0; i < strips && next == ROOMS; i++) {
			result = read_fetched(job, room(i));
			if (result != ESP_OK) {
				return result;
			}
			const uint32_t changed =
				changed_tiles(job, room(i), known->tiles[x / TILE]);
			if (changed != 0) {
				result = enlarge_strip(job, i, x, changed);
				next = 1;
			}
			x += TILE;
		}
		if (result != ESP_OK) {
			return result;
		}
		const unsigned int left = (width - x) / TILE;
		strips = next < left ? next : left;
		batch_fetch(job, x, strips);
		if (batch.count > 0) {
			result = batch_start();
		}
	}
	return result;
}

static esp_err_t enlarge_whole(const Job* job, EnlargedFrame* known) {
	for (unsigned int x = 0; x < job->placement->picture.width; x += TILE) {
		const esp_err_t fetched = fetch_strip(job, x);
		if (fetched != ESP_OK) {
			return fetched;
		}
		const esp_err_t result = enlarge_column(job, x, known->tiles[x / TILE]);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

static uint32_t drawn_bands(const FramebufferView* view,
							const EnlargedFrame* known, bool all) {
	if (all || known->pixels != view->pixels) {
		return UINT32_MAX;
	}
	uint32_t bands = 0;
	for (unsigned int i = 0; i < FRAMEBUFFER_BANDS; i++) {
		if ((int32_t)(view->bands[i] - known->number) > 0) {
			bands |= 1U << i;
		}
	}
	return bands;
}

static Run run_of(uint32_t bands, unsigned int height) {
	const unsigned int top = (unsigned int)__builtin_ctz(bands) * TILE;
	const unsigned int end = (32U - (unsigned int)__builtin_clz(bands)) * TILE;
	return (Run){top, (end < height ? end : height) - top};
}

static unsigned int split_runs(uint32_t bands, unsigned int height,
							   Run runs[RUNS]) {
	unsigned int gap = 0;
	unsigned int after = 0;
	unsigned int empty = 0;
	for (unsigned int i = (unsigned int)__builtin_ctz(bands);
		 bands >> i != 0 && i < 31U; i++) {
		empty = (bands >> i & 1U) != 0 ? 0 : empty + 1U;
		if (empty > gap) {
			gap = empty;
			after = i + 1U;
		}
	}
	if (gap == 0) {
		runs[0] = run_of(bands, height);
		return 1;
	}
	runs[0] = run_of(bands & ((1U << after) - 1U), height);
	runs[1] = run_of(bands >> after << after, height);
	return 2;
}

esp_err_t enlarge(const FramebufferView* view,
				  const DisplayPlacement* placement, bool all,
				  uint16_t* frame) {
	const bool touched = all;
	EnlargedFrame* known = enlarged_frame(frame);
	if (known == NULL) {
		all = true;
		known = enlarged_frame(NULL);
	}
	known->frame = NULL;
	const unsigned int width = placement->picture.width;
	const unsigned int height = placement->picture.height;
	const uint32_t inside = UINT32_MAX >> (32U - (height + TILE - 1U) / TILE);
	const uint32_t bands = drawn_bands(view, known, all) & inside;
	known->pixels = view->pixels;
	known->number = view->number;
	if (bands == 0) {
		known->frame = frame;
		return ESP_OK;
	}
	Job job = {.view = view,
			   .placement = placement,
			   .frame = frame,
			   .all = all,
			   .touched = touched,
			   .bands = bands};
	job.count = split_runs(bands, height, job.runs);
	for (unsigned int i = 0; i < job.count; i++) {
		const Run* run = &job.runs[i];
		const esp_err_t written = esp_cache_msync(
			(void*)(uintptr_t)(view->pixels + run->top * view->stride),
			((run->rows - 1U) * view->stride + width) * sizeof(*frame),
			ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
		if (written != ESP_OK) {
			return written;
		}
	}
	const esp_err_t held = block_copy_hold();
	if (held != ESP_OK) {
		return held;
	}
	const esp_err_t result = display_half_steps(placement)
								 ? enlarge_half(&job, known)
								 : enlarge_whole(&job, known);
	if (result != ESP_OK) {
		(void)block_copy_wait(BLOCK_COPY_TIMEOUT_MS);
		block_copy_release();
		return result;
	}
	if (!block_copy_wait(BLOCK_COPY_TIMEOUT_MS)) {
		return ESP_ERR_TIMEOUT;
	}
	block_copy_release();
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
