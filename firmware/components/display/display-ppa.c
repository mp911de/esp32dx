#include "display-ppa.h"

#include <string.h>

#include "block-copy.h"
#include "driver/ppa.h"
#include "enlarge.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pixel-repeat.h"
#include "pixel-widen.h"
#include "psram.h"

enum { CONVERT_TIMEOUT_MS = 100 };

static const char* const tag = "display";
static ppa_client_handle_t converter;
static void* resized_room;
static uint16_t* resized;
static size_t resized_bytes;
static bool refused;
static SemaphoreHandle_t converted;
static bool converting;
static const char* path;

const char* display_ppa_path(void) { return path; }

bool display_ppa_pending(void) { return converting || block_copy_pending(); }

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
	if (converting || !block_copy_wait(timeout_ms)) {
		return false;
	}
	block_copy_release();
	return true;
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

static bool resize_nns(const DisplayPlacement* placement,
					   const DisplayRect* area, const uint16_t* pixels,
					   size_t stride) {
	const unsigned int wide = placement->nns_x;
	const unsigned int high = placement->nns_y;
	const size_t width = (size_t)placement->picture.width * wide;
	const size_t bytes =
		width * placement->picture.height * high * sizeof(*resized);
	if (resized_bytes < bytes) {
		psram_give(PSRAM_PICTURE, resized_room);
		resized_room = psram_take(PSRAM_PICTURE, bytes + WIDEN_ALIGNMENT);
		resized_bytes = resized_room ? bytes : 0;
		resized = (uint16_t*)(((uintptr_t)resized_room + WIDEN_ALIGNMENT - 1U) /
							  WIDEN_ALIGNMENT * WIDEN_ALIGNMENT);
		if (!resized_room) {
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
	if (pixel_widen_ready() && placement->picture.width == WIDEN_ACROSS &&
		placement->picture.height == WIDEN_DOWN && wide == WIDEN_TIMES &&
		high == WIDEN_TIMES) {
		const esp_err_t result =
			pixel_widen(pixels, stride, area->y, area->height, resized);
		if (result == ESP_OK) {
			return true;
		}
		ESP_LOGE(tag, "Pixel widening off until the Device restarts: %s",
				 esp_err_to_name(result));
		pixel_widen_close();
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
							  const DisplayRect* uncovered,
							  const DisplayRect* changed, uint16_t* frame) {
	const DisplaySize output = placement->output;
	const size_t frame_bytes =
		(size_t)output.width * output.height * sizeof(*frame);
	unsigned int wide = 1;
	unsigned int high = 1;
	DisplayPart part;
	if (changed != NULL ? display_area(placement, changed, &part)
						: display_part(placement, uncovered, &part)) {
		const bool resizes =
			placement->nns_x * placement->nns_y > 1U &&
			resize_nns(placement, &part.picture, rows + left, stride);
		if (resizes) {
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
		.out = {.buffer = pixel_repeat_source(frame),
				.buffer_size = REPEAT_TURNED_BYTES,
				.pic_w = REPEAT_DOWN,
				.pic_h = REPEAT_ACROSS,
				.srm_cm = PPA_SRM_COLOR_MODE_RGB565},
		.rotation_angle = ppa_angle(placement->rotation),
		.scale_x = 1.0F,
		.scale_y = 1.0F,
		.mode = PPA_TRANS_MODE_NON_BLOCKING};
	esp_err_t result =
		touched ? esp_cache_msync(frame, REPEAT_FRAME_BYTES,
								  ESP_CACHE_MSYNC_FLAG_DIR_C2M |
									  ESP_CACHE_MSYNC_FLAG_INVALIDATE |
									  ESP_CACHE_MSYNC_FLAG_UNALIGNED)
				: ESP_OK;
	if (result != ESP_OK) {
		return result;
	}
	result = ppa_do_scale_rotate_mirror(converter, &operation);
	if (result != ESP_OK) {
		return result;
	}
	converting = true;
	result = pixel_repeat_prepare(frame);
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
							 const DisplayRect* changed, bool hidden,
							 uint16_t* frame) {
	const unsigned int left =
		(unsigned int)((size_t)(view->pixels - source->canvas) % view->stride);
	if (hidden && repeats(placement)) {
		path = "BitScrambler";
		enlarge_forget(frame);
		const esp_err_t result =
			repeat_pixels(placement, view->pixels - left, left, view->stride,
						  clear || overdrawn, frame);
		if (result == ESP_OK || converting) {
			return result;
		}
		ESP_LOGE(tag, "Pixel repeat off until the Device restarts: %s",
				 esp_err_to_name(result));
		pixel_repeat_close();
	}
	if (display_keeps_edges(view, placement)) {
		path = "2D-DMA";
		const esp_err_t result =
			enlarge(view, placement, clear || overdrawn, frame);
		return result == ESP_OK && clear ? clear_bars(placement, frame)
										 : result;
	}
	path = "PPA";
	enlarge_forget(frame);
	return scale_rotate(placement, view->pixels - left, left, view->stride,
						clear, uncovered, changed, frame);
}

esp_err_t display_ppa_open(const DisplayOutput* screen) {
	converted = xSemaphoreCreateBinary();
	if (!converted) {
		return ESP_ERR_NO_MEM;
	}
	const bool enlarges = screen->size.width == REPEAT_LINE &&
						  screen->size.height == REPEAT_LINES;
	esp_err_t result = enlarges ? enlarge_open() : ESP_OK;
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
	if (enlarges) {
		RepeatRoom rooms[REPEAT_ROOMS];
		enlarge_rooms(rooms);
		result = pixel_repeat_open(rooms);
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Pixel repeat off: %s", esp_err_to_name(result));
			pixel_repeat_close();
		}
	}
	const bool widens = screen->rotation != DISPLAY_ROTATION_0 &&
						screen->size.width == 720 &&
						screen->size.height == 1280;
	if (widens) {
		result = pixel_widen_open();
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Pixel widening off: %s", esp_err_to_name(result));
			pixel_widen_close();
		}
	}
	return clear_frames(screen);
}

bool display_ppa_close(void) {
	if (!display_ppa_wait(CONVERT_TIMEOUT_MS)) {
		ESP_LOGE(
			tag,
			"Display off: a %s never finished, so its frames and converter "
			"stay reserved until the Device restarts.",
			converting ? "PPA conversion" : "block copy");
		return false;
	}
	psram_give(PSRAM_PICTURE, resized_room);
	resized_room = NULL;
	resized_bytes = 0;
	if (converter) {
		ppa_unregister_client(converter);
		converter = NULL;
	}
	pixel_repeat_close();
	pixel_widen_close();
	enlarge_close();
	if (converted) {
		vSemaphoreDelete(converted);
		converted = NULL;
	}
	return true;
}
