#include "display-ppa.h"

#include <string.h>

#include "driver/ppa.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

enum { CONVERT_TIMEOUT_MS = 100 };

static const char* const tag = "display";
static ppa_client_handle_t converter;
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

static esp_err_t scale_rotate(const DisplayPlacement* placement,
							  const uint16_t* rows, unsigned int left,
							  size_t stride, bool clear, const DisplayRect* bar,
							  bool under, uint16_t* frame) {
	const DisplaySize output = placement->output;
	const size_t frame_bytes =
		(size_t)output.width * output.height * sizeof(*frame);
	if (clear) {
		if (!display_clear_bars_rgb565(placement, frame, output.width)) {
			return ESP_ERR_INVALID_SIZE;
		}
		const esp_err_t result =
			esp_cache_msync(frame, frame_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
		if (result != ESP_OK) {
			return result;
		}
	}
	DisplayPart parts[DISPLAY_PARTS];
	const size_t count = display_parts(placement, bar, under, parts);
	for (size_t i = 0; i < count; i++) {
		const DisplayPart* part = &parts[i];
		const ppa_srm_oper_config_t operation = {
			.in = {.buffer = rows,
				   .pic_w = (uint32_t)stride,
				   .pic_h = placement->picture.height,
				   .block_w = part->picture.width,
				   .block_h = part->picture.height,
				   .block_offset_x = left + part->picture.x,
				   .block_offset_y = part->picture.y,
				   .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
			.out = {.buffer = frame,
					.buffer_size = frame_bytes,
					.pic_w = output.width,
					.pic_h = output.height,
					.block_offset_x = part->x,
					.block_offset_y = part->y,
					.srm_cm = PPA_SRM_COLOR_MODE_RGB565},
			.rotation_angle = ppa_angle(placement->rotation),
			.scale_x = (float)placement->scale_x / 16.0F,
			.scale_y = (float)placement->scale_y / 16.0F,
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
	return ESP_OK;
}

static esp_err_t check_converter(const DisplayOutput* screen, size_t stride) {
	const DisplaySize output = screen->size;
	const size_t frame_bytes = screen->frame_bytes;
	uint16_t* const* frames = screen->frames;
	uint16_t* rows = frames[0];

	const bool turned = screen->rotation != DISPLAY_ROTATION_0;
	const unsigned int across = turned ? output.height : output.width;
	const unsigned int down = turned ? output.width : output.height;
	unsigned int height_room =
		(unsigned int)(frame_bytes / sizeof(*rows) / stride);
	height_room = height_room < down ? height_room : down;
	const unsigned int width_room =
		stride < across ? (unsigned int)stride : across;
	const DisplaySize sizes[] = {{720, 400},
								 {width_room < 800 ? width_room : 800,
								  height_room < 600 ? height_room : 600},
								 {width_room, height_room}};
	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		DisplayPlacement placement;
		if (sizes[i].width > stride || sizes[i].height > height_room ||
			!display_place(sizes[i], output, screen->rotation, &placement)) {
			return ESP_ERR_INVALID_SIZE;
		}
		if (placement.scale_x != 16 || placement.scale_y != 16) {
			continue;
		}
		const unsigned int left = (unsigned int)(stride - sizes[i].width) / 2;
		for (unsigned int y = 0; y < sizes[i].height; y++) {
			for (unsigned int x = 0; x < sizes[i].width; x++) {
				rows[(size_t)y * stride + left + x] = framebuffer_rgb565(
					((x & 255U) << 16) | ((y & 255U) << 8) | ((x + y) & 255U));
			}
		}
		esp_err_t result = scale_rotate(&placement, rows, left, stride, true,
										NULL, false, frames[1]);
		if (result != ESP_OK) {
			return result;
		}
		unsigned int mismatches = 0;
		for (unsigned int y = 0; y < output.height; y++) {
			for (unsigned int x = 0; x < output.width; x++) {
				const bool inside = x >= placement.x && y >= placement.y &&
									x < placement.x + placement.width &&
									y < placement.y + placement.height;
				const unsigned int dx = x - placement.x;
				const unsigned int dy = y - placement.y;
				unsigned int px = dx;
				unsigned int py = dy;
				if (placement.rotation == DISPLAY_ROTATION_90) {
					px = dy;
					py = placement.picture.height - 1U - dx;
				} else if (placement.rotation == DISPLAY_ROTATION_270) {
					px = placement.picture.width - 1U - dy;
					py = dx;
				}
				const uint16_t expected =
					inside ? rows[(size_t)py * stride + left + px] : 0;
				const uint16_t actual = frames[1][(size_t)y * output.width + x];
				if (actual != expected) {
					ESP_LOGE(tag,
							 "PPA reference parity failed %ux%u at %u,%u: "
							 "expected %04x from %u,%u, got %04x",
							 sizes[i].width, sizes[i].height, x, y, expected,
							 px, py, actual);
					if (++mismatches >= 6) {
						return ESP_ERR_INVALID_CRC;
					}
				}
			}
		}
		if (mismatches != 0) {
			return ESP_ERR_INVALID_CRC;
		}
		ESP_LOGI(tag, "PPA reference parity passed %ux%u", sizes[i].width,
				 sizes[i].height);
	}
	for (unsigned int i = 0; i < screen->frame_count; i++) {
		memset(frames[i], 0, frame_bytes);
		esp_err_t result = esp_cache_msync(frames[i], frame_bytes,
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
							 const DisplayRect* bar, bool under,
							 uint16_t* frame) {
	const unsigned int left =
		(unsigned int)((size_t)(view->pixels - source->canvas) % view->stride);
	return scale_rotate(placement, view->pixels - left, left, view->stride,
						clear, bar, under, frame);
}

esp_err_t display_ppa_open(const DisplayOutput* screen, size_t stride) {
	converted = xSemaphoreCreateBinary();
	if (!converted) {
		return ESP_ERR_NO_MEM;
	}
	const ppa_client_config_t ppa = {.oper_type = PPA_OPERATION_SRM};
	esp_err_t result = ppa_register_client(&ppa, &converter);
	if (result != ESP_OK) {
		return result;
	}
	const ppa_event_callbacks_t conversion = {.on_trans_done = conversion_done};
	result = ppa_client_register_event_callbacks(converter, &conversion);
	if (result != ESP_OK) {
		return result;
	}
	if (screen->frame_count == 1) {
		ESP_LOGW(tag,
				 "%s PPA reference parity skipped: one frame leaves no room "
				 "for a reference picture",
				 screen->name);
		memset(screen->frames[0], 0, screen->frame_bytes);
		return esp_cache_msync(screen->frames[0], screen->frame_bytes,
							   ESP_CACHE_MSYNC_FLAG_DIR_C2M);
	}
	return check_converter(screen, stride);
}

bool display_ppa_close(void) {
	if (!display_ppa_wait(CONVERT_TIMEOUT_MS)) {
		ESP_LOGE(tag,
				 "Display off: a PPA conversion never finished, so its frames "
				 "and converter stay reserved until the Device restarts.");
		return false;
	}
	if (converter) {
		ppa_unregister_client(converter);
		converter = NULL;
	}
	if (converted) {
		vSemaphoreDelete(converted);
		converted = NULL;
	}
	return true;
}
