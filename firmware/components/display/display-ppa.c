#include "display-ppa.h"

#include <string.h>

#include "block-copy.h"
#include "driver/ppa.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pixel-repeat.h"
#include "psram.h"

enum { CONVERT_TIMEOUT_MS = 100 };

static const char* const tag = "display";
static ppa_client_handle_t converter;
static uint16_t* resized;
static size_t resized_bytes;
static bool refused;
static SemaphoreHandle_t converted;
static bool converting;

bool display_ppa_pending(void) { return converting; }

static bool IRAM_ATTR conversion_done(ppa_client_handle_t client,
									  ppa_event_data_t* event, void* context) {
	(void)client;
	(void)event;
	(void)context;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(converted, &wake);
	return wake == pdTRUE;
}

bool display_ppa_wait(unsigned int timeout_ms) {
	if (converting &&
		xSemaphoreTake(converted, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
		converting = false;
	}
	return !converting;
}

static ppa_srm_rotation_angle_t ppa_angle(DisplayRotation rotation) {
	return rotation == DISPLAY_ROTATION_90    ? PPA_SRM_ROTATION_ANGLE_270
		   : rotation == DISPLAY_ROTATION_270 ? PPA_SRM_ROTATION_ANGLE_90
											  : PPA_SRM_ROTATION_ANGLE_0;
}

static esp_err_t clear_bars(const DisplayPlacement* placement,
							uint16_t* frame) {
	const DisplaySize output = placement->output;
	return display_clear_bars_rgb565(placement, frame, output.width)
			   ? esp_cache_msync(
					 frame,
					 (size_t)output.width * output.height * sizeof(*frame),
					 ESP_CACHE_MSYNC_FLAG_DIR_C2M)
			   : ESP_ERR_INVALID_SIZE;
}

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

static void forget_enlarged(const uint16_t* frame) {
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

static esp_err_t copy(const BlockCopy* copies, unsigned int count) {
	if (!display_ppa_wait(CONVERT_TIMEOUT_MS)) {
		return ESP_ERR_TIMEOUT;
	}
	const esp_err_t result = block_copy_start(copies, count);
	converting = result == ESP_OK;
	return result;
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
	const esp_err_t result = copy(&column, 1);
	if (result != ESP_OK) {
		return result;
	}
	return display_ppa_wait(CONVERT_TIMEOUT_MS)
			   ? esp_cache_msync(strip, STRIP_BYTES,
								 ESP_CACHE_MSYNC_FLAG_DIR_M2C)
			   : ESP_ERR_TIMEOUT;
}

static esp_err_t enlarge_part(const DisplayPlacement* placement,
							  const DisplayPart* part, uint16_t* frame) {
	static unsigned int block;
	const DisplayRect area = part->picture;
	const DisplayRepeat repeat = display_repeat(placement);
	const size_t line = placement->output.width;
	const unsigned int step = BLOCK_LINES / repeat.built * repeat.columns;
	const bool clockwise = placement->rotation == DISPLAY_ROTATION_90;
	const uint16_t* top = strip + area.y * TILE;
	uint16_t* to = frame + part->y * line;
	esp_err_t result = write_back(
		to, area.width / repeat.columns * repeat.shown * line * sizeof(*to));
	for (unsigned int done = 0; result == ESP_OK && done < area.width;
		 done += step) {
		const unsigned int columns =
			area.width - done < step ? area.width - done : step;
		const unsigned int groups = columns / repeat.columns;
		block = 1U - block;
		display_build_lines(
			placement, top + (clockwise ? done : area.width - done - columns),
			TILE, (DisplaySize){columns, area.height}, blocks[block],
			BLOCK_LINE);
		result = write_back(blocks[block], BLOCK_BYTES);
		if (result != ESP_OK) {
			return result;
		}
		BlockCopy copies[BLOCK_COPIES];
		for (unsigned int i = 0; i < repeat.shown; i++) {
			copies[i] = (BlockCopy){
				.from = blocks[block] +
						(size_t)BLOCK_LINE * display_built_line(placement, i),
				.from_stride = BLOCK_LINE * repeat.built,
				.to = to + i * line + part->x,
				.to_stride = line * repeat.shown,
				.width = area.height * placement->scale_y / 16U,
				.height = groups};
		}
		result = copy(copies, repeat.shown);
		to += groups * repeat.shown * line;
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

static esp_err_t enlarge(const FramebufferView* view,
						 const DisplayPlacement* placement, bool clear,
						 bool overdrawn, uint16_t* frame) {
	EnlargedFrame* known = enlarged_frame(frame);
	const bool all = clear || overdrawn || known == NULL;
	if (known == NULL) {
		known = enlarged_frame(NULL);
	}
	known->frame = NULL;
	const unsigned int width = placement->picture.width;
	const esp_err_t written =
		write_back((void*)(uintptr_t)view->pixels,
				   ((placement->picture.height - 1U) * view->stride + width) *
					   sizeof(*frame));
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
	if (!display_ppa_wait(CONVERT_TIMEOUT_MS)) {
		return ESP_ERR_TIMEOUT;
	}
	known->frame = frame;
	return clear ? clear_bars(placement, frame) : ESP_OK;
}

static bool resize_nns(const DisplayPlacement* placement,
					   const DisplayRect* area, const uint16_t* pixels,
					   size_t stride) {
	const unsigned int wide = placement->nns_x;
	const unsigned int high = placement->nns_y;
	const size_t width = (size_t)placement->picture.width * wide;
	const size_t bytes =
		width * placement->picture.height * high * sizeof(*resized);
	if (resized_bytes < bytes) {
		psram_give(PSRAM_PICTURE, resized);
		resized = psram_take(PSRAM_PICTURE, bytes);
		resized_bytes = resized ? bytes : 0;
		if (!resized) {
			if (!refused) {
				ESP_LOGW(tag,
						 "No memory for nearest-neighbour scaling, so this "
						 "picture is "
						 "scaled bilinear only.");
			}
			refused = true;
			return false;
		}
	}
	const size_t left = (size_t)area->x * wide;
	const size_t span = (size_t)area->width * wide;
	for (unsigned int y = area->y; y < area->y + area->height; y++) {
		const uint16_t* from = pixels + (size_t)y * stride + area->x;
		uint16_t* line = resized + (size_t)y * high * width + left;
		uint16_t* to = line;
		for (unsigned int x = 0; x < area->width; x++) {
			for (unsigned int i = 0; i < wide; i++) {
				*to++ = from[x];
			}
		}
		for (unsigned int i = 1; i < high; i++) {
			memcpy(line + i * width, line, span * sizeof(*line));
		}
	}
	return true;
}

static esp_err_t scale_rotate(const DisplayPlacement* placement,
							  const uint16_t* rows, unsigned int left,
							  size_t stride, bool clear,
							  const DisplayRect* uncovered, uint16_t* frame) {
	const DisplaySize output = placement->output;
	const size_t frame_bytes =
		(size_t)output.width * output.height * sizeof(*frame);
	unsigned int wide = 1;
	unsigned int high = 1;
	DisplayPart part;
	if (display_part(placement, uncovered, &part)) {
		if (placement->nns_x * placement->nns_y > 1U &&
			resize_nns(placement, &part.picture, rows + left, stride)) {
			wide = placement->nns_x;
			high = placement->nns_y;
			rows = resized;
			left = 0;
			stride = (size_t)placement->picture.width * wide;
		}
		const ppa_srm_oper_config_t operation = {
			.in = {.buffer = rows,
				   .pic_w = (uint32_t)stride,
				   .pic_h = placement->picture.height * high,
				   .block_w = part.picture.width * wide,
				   .block_h = part.picture.height * high,
				   .block_offset_x = left + part.picture.x * wide,
				   .block_offset_y = part.picture.y * high,
				   .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
			.out = {.buffer = frame,
					.buffer_size = frame_bytes,
					.pic_w = output.width,
					.pic_h = output.height,
					.block_offset_x = part.x,
					.block_offset_y = part.y,
					.srm_cm = PPA_SRM_COLOR_MODE_RGB565},
			.rotation_angle = ppa_angle(placement->rotation),
			.scale_x = (float)placement->scale_x / (16.0F * (float)wide),
			.scale_y = (float)placement->scale_y / (16.0F * (float)high),
			.mode = PPA_TRANS_MODE_NON_BLOCKING};
		const esp_err_t result =
			ppa_do_scale_rotate_mirror(converter, &operation);
		if (result != ESP_OK) {
			return result;
		}
		converting = true;
		if (!display_ppa_wait(CONVERT_TIMEOUT_MS)) {
			return ESP_ERR_TIMEOUT;
		}
	}
	return clear ? clear_bars(placement, frame) : ESP_OK;
}

static bool repeats(const DisplayPlacement* placement) {
	return pixel_repeat_ready() && placement->picture.width == REPEAT_ACROSS &&
		   placement->picture.height == REPEAT_DOWN &&
		   placement->nns_x == REPEAT_TIMES && placement->nns_y == REPEAT_TIMES;
}

static esp_err_t repeat_pixels(const DisplayPlacement* placement,
							   const uint16_t* rows, unsigned int left,
							   size_t stride, bool touched, uint16_t* frame) {
	const ppa_srm_oper_config_t operation = {
		.in = {.buffer = rows,
			   .pic_w = (uint32_t)stride,
			   .pic_h = REPEAT_DOWN,
			   .block_w = REPEAT_ACROSS,
			   .block_h = REPEAT_DOWN,
			   .block_offset_x = left,
			   .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
		.out = {.buffer = pixel_repeat_turned(frame),
				.buffer_size = REPEAT_TURNED_BYTES,
				.pic_w = REPEAT_DOWN,
				.pic_h = REPEAT_ACROSS,
				.srm_cm = PPA_SRM_COLOR_MODE_RGB565},
		.rotation_angle = ppa_angle(placement->rotation),
		.scale_x = 1.0F,
		.scale_y = 1.0F,
		.mode = PPA_TRANS_MODE_NON_BLOCKING};
	esp_err_t result = touched ? write_back(frame, REPEAT_FRAME_BYTES) : ESP_OK;
	if (result != ESP_OK) {
		return result;
	}
	result = ppa_do_scale_rotate_mirror(converter, &operation);
	if (result != ESP_OK) {
		return result;
	}
	converting = true;
	result = pixel_repeat_aim(frame);
	if (!display_ppa_wait(CONVERT_TIMEOUT_MS)) {
		return ESP_ERR_TIMEOUT;
	}
	return result == ESP_OK ? pixel_repeat_run() : result;
}

static esp_err_t clear_frames(const DisplayOutput* screen) {
	for (unsigned int i = 0; i < DISPLAY_PORT_FRAMES; i++) {
		memset(screen->frames[i], 0, screen->frame_bytes);
		const esp_err_t result =
			esp_cache_msync(screen->frames[i], screen->frame_bytes,
							ESP_CACHE_MSYNC_FLAG_DIR_C2M);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

esp_err_t display_ppa_render(const Framebuffer* source,
							 const FramebufferView* view,
							 const DisplayPlacement* placement, bool clear,
							 bool overdrawn, const DisplayRect* uncovered,
							 bool hidden, uint16_t* frame) {
	const unsigned int left =
		(unsigned int)((size_t)(view->pixels - source->canvas) % view->stride);
	if (hidden && repeats(placement)) {
		forget_enlarged(frame);
		const esp_err_t result =
			repeat_pixels(placement, view->pixels - left, left, view->stride,
						  clear || overdrawn || uncovered != NULL, frame);
		if (result == ESP_OK || converting) {
			return result;
		}
		ESP_LOGE(tag, "Pixel repeat off until the Device restarts: %s",
				 esp_err_to_name(result));
		pixel_repeat_close();
	}
	if (display_keeps_edges(view, placement)) {
		return enlarge(view, placement, clear, overdrawn || uncovered != NULL,
					   frame);
	}
	forget_enlarged(frame);
	return scale_rotate(placement, view->pixels - left, left, view->stride,
						clear, uncovered, frame);
}

esp_err_t display_ppa_open(const DisplayOutput* screen) {
	converted = xSemaphoreCreateBinary();
	if (!converted) {
		return ESP_ERR_NO_MEM;
	}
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
	esp_err_t result = block_copy_open(converted);
	if (result != ESP_OK) {
		return result;
	}
	const ppa_client_config_t ppa = {.oper_type = PPA_OPERATION_SRM};
	result = ppa_register_client(&ppa, &converter);
	if (result != ESP_OK) {
		return result;
	}
	const ppa_event_callbacks_t conversion = {.on_trans_done = conversion_done};
	result = ppa_client_register_event_callbacks(converter, &conversion);
	if (result != ESP_OK) {
		return result;
	}
	if (screen->size.width == REPEAT_LINE &&
		screen->size.height == REPEAT_LINES) {
		const RepeatRoom rooms[REPEAT_ROOMS] = {{strip, STRIP_BYTES},
												{blocks[0], BLOCK_BYTES},
												{blocks[1], BLOCK_BYTES}};
		result = pixel_repeat_open(rooms);
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Pixel repeat off: %s", esp_err_to_name(result));
			pixel_repeat_close();
		}
	}
	return clear_frames(screen);
}

bool display_ppa_close(void) {
	if (!display_ppa_wait(CONVERT_TIMEOUT_MS)) {
		ESP_LOGE(tag,
				 "Display off: a PPA conversion never finished, so its frames "
				 "and converter stay reserved until the Device restarts.");
		return false;
	}
	psram_give(PSRAM_PICTURE, resized);
	resized = NULL;
	resized_bytes = 0;
	if (converter) {
		ppa_unregister_client(converter);
		converter = NULL;
	}
	pixel_repeat_close();
	block_copy_close();
	heap_caps_free(strip);
	strip = NULL;
	for (unsigned int i = 0; i < 2; i++) {
		heap_caps_free(blocks[i]);
		blocks[i] = NULL;
	}
	if (converted) {
		vSemaphoreDelete(converted);
		converted = NULL;
	}
	return true;
}
