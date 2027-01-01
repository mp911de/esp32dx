#include "picture-draw.h"

#include <stdlib.h>

#include "driver/ppa.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pixel-sync.h"

enum {
	TILE = 64,
	TILES = 2,
	TILE_BYTES = TILE * TILE * 3,
	TILE_ALIGNMENT = 64,
	LEAST_FILL = 2048,
	LEAST_BLIT = 2304,
	LEAST_ROWS = 16,
	TIMEOUT_MS = 200
};

static const char* const tag = "display";
static ppa_client_handle_t filler;
static ppa_client_handle_t turner;
static SemaphoreHandle_t filled;
static SemaphoreHandle_t vacant;
static uint8_t* tiles[TILES];
static bool stuck;

static bool IRAM_ATTR picture_transfer_done_isr(ppa_client_handle_t client,
												ppa_event_data_t* event,
												void* context) {
	(void)client;
	(void)event;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR((SemaphoreHandle_t)context, &wake);
	return wake == pdTRUE;
}

static ppa_out_pic_blk_config_t picture_output_block(
	const Framebuffer* framebuffer, FramebufferRect to) {
	const FramebufferPanel* panel = &framebuffer->panel;
	const bool leftward = panel->across < 0;
	const bool upward = panel->down < 0;
	const size_t stride = (size_t)labs(panel->across);
	uint16_t* first = panel->origin;
	first += leftward ? (ptrdiff_t)(panel->width - 1U) * panel->across : 0;
	first += upward ? (ptrdiff_t)(panel->height - 1U) * panel->down : 0;
	return (ppa_out_pic_blk_config_t){
		.buffer = first,
		.buffer_size = panel->width * stride * sizeof(*first),
		.pic_w = stride,
		.pic_h = panel->width,
		.block_offset_x = upward ? panel->height - to.y - to.height : to.y,
		.block_offset_y = leftward ? panel->width - to.x - to.width : to.x,
		.srm_cm = PPA_SRM_COLOR_MODE_RGB565};
}

static esp_err_t picture_sync_rows(const Framebuffer* framebuffer,
								   FramebufferRect to, int direction) {
	const ppa_out_pic_blk_config_t block =
		picture_output_block(framebuffer, to);
	return pixel_sync(
		(const uint16_t*)block.buffer + block.block_offset_y * block.pic_w,
		to.width * block.pic_w, direction);
}

static bool picture_wait_or_disable(Framebuffer* framebuffer,
									SemaphoreHandle_t done) {
	if (xSemaphoreTake(done, pdMS_TO_TICKS(TIMEOUT_MS)) == pdTRUE) {
		return true;
	}
	stuck = true;
	framebuffer->fill_rect = NULL;
	framebuffer->blit_rect = NULL;
	ESP_LOGE(tag, "Fills and bitmaps stay on the CPU: the PPA never finished");
	return false;
}

static bool picture_fill_rect(Framebuffer* framebuffer, FramebufferRect to,
							  uint16_t pixel) {
	if (to.width * to.height < LEAST_FILL) {
		return false;
	}
	ppa_fill_oper_config_t operation = {
		.out = picture_output_block(framebuffer, to),
		.fill_block_w = to.height,
		.fill_block_h = to.width,
		.fill_color_val = 0xff000000U | framebuffer_rgb888(pixel),
		.mode = PPA_TRANS_MODE_NON_BLOCKING,
		.user_data = filled};
	operation.out.fill_cm = PPA_FILL_COLOR_MODE_RGB565;
	return ppa_do_fill(filler, &operation) == ESP_OK &&
		   picture_wait_or_disable(framebuffer, filled) &&
		   picture_sync_rows(framebuffer, to, ESP_CACHE_MSYNC_FLAG_DIR_M2C) ==
			   ESP_OK;
}

static bool picture_rotate_tile(const Framebuffer* framebuffer,
								FramebufferRect to, const uint8_t* tile,
								bool rgb888) {
	const ppa_srm_oper_config_t operation = {
		.in = {.buffer = tile,
			   .pic_w = TILE,
			   .pic_h = TILE,
			   .block_w = to.width,
			   .block_h = to.height,
			   .srm_cm = rgb888 ? PPA_SRM_COLOR_MODE_RGB888
								: PPA_SRM_COLOR_MODE_RGB565},
		.out = picture_output_block(framebuffer, to),
		.rotation_angle = framebuffer->panel.across < 0
							  ? PPA_SRM_ROTATION_ANGLE_90
							  : PPA_SRM_ROTATION_ANGLE_270,
		.scale_x = 1.0F,
		.scale_y = 1.0F,
		.mode = PPA_TRANS_MODE_NON_BLOCKING,
		.user_data = vacant};
	return ppa_do_scale_rotate_mirror(turner, &operation) == ESP_OK;
}

static unsigned int picture_tile_rows(unsigned int left) {
	if (left <= TILE) {
		return left;
	}
	return left < TILE + LEAST_ROWS ? TILE / 2 : TILE;
}

static bool picture_blit_rect(Framebuffer* framebuffer, FramebufferRect to,
							  FramebufferReadRow* read_row, void* context,
							  bool rgb888) {
	const size_t line = TILE * (rgb888 ? 3U : 2U);
	if (to.height < LEAST_ROWS || to.width * to.height < LEAST_BLIT) {
		return false;
	}
	bool done = picture_sync_rows(framebuffer, to,
								  ESP_CACHE_MSYNC_FLAG_DIR_C2M) == ESP_OK;
	unsigned int next = 0;
	unsigned int height = 0;
	for (unsigned int y = 0; done && y < to.height; y += height) {
		height = picture_tile_rows(to.height - y);
		for (unsigned int x = 0; done && x < to.width; x += TILE) {
			const unsigned int width =
				to.width - x < TILE ? to.width - x : TILE;
			if (!picture_wait_or_disable(framebuffer, vacant)) {
				return false;
			}
			uint8_t* tile = tiles[next++ % TILES];
			for (unsigned int i = 0; i < height; i++) {
				read_row(context, x, y + i, width, tile + i * line);
			}
			done = picture_rotate_tile(
				framebuffer,
				(FramebufferRect){to.x + x, to.y + y, width, height}, tile,
				rgb888);
			if (!done) {
				xSemaphoreGive(vacant);
			}
		}
	}
	for (unsigned int i = 0; i < TILES; i++) {
		if (!picture_wait_or_disable(framebuffer, vacant)) {
			return false;
		}
	}
	for (unsigned int i = 0; i < TILES; i++) {
		xSemaphoreGive(vacant);
	}
	return picture_sync_rows(framebuffer, to, ESP_CACHE_MSYNC_FLAG_DIR_M2C) ==
			   ESP_OK &&
		   done;
}

static esp_err_t picture_client_open(ppa_operation_t operation,
									 uint32_t pending,
									 ppa_data_burst_length_t burst,
									 ppa_client_handle_t* client) {
	const ppa_client_config_t config = {.oper_type = operation,
										.max_pending_trans_num = pending,
										.data_burst_length = burst};
	const ppa_event_callbacks_t events = {.on_trans_done =
											  picture_transfer_done_isr};
	const esp_err_t result = ppa_register_client(&config, client);
	return result == ESP_OK
			   ? ppa_client_register_event_callbacks(*client, &events)
			   : result;
}

esp_err_t picture_draw_open(Framebuffer* framebuffer) {
	if (labs(framebuffer->panel.across) == 1) {
		return ESP_OK;
	}
	filled = xSemaphoreCreateBinary();
	vacant = xSemaphoreCreateCounting(TILES, TILES);
	bool room = filled != NULL && vacant != NULL;
	for (unsigned int i = 0; i < TILES; i++) {
		tiles[i] = heap_caps_aligned_alloc(
			TILE_ALIGNMENT, TILE_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
		room = room && tiles[i] != NULL;
	}
	if (!room) {
		return ESP_ERR_NO_MEM;
	}
	esp_err_t result = picture_client_open(PPA_OPERATION_FILL, 1,
										   PPA_DATA_BURST_LENGTH_32, &filler);
	if (result == ESP_OK) {
		result = picture_client_open(PPA_OPERATION_SRM, TILES,
									 PPA_DATA_BURST_LENGTH_128, &turner);
	}
	if (result == ESP_OK) {
		framebuffer->fill_rect = picture_fill_rect;
		framebuffer->blit_rect = picture_blit_rect;
	}
	return result;
}

void picture_draw_close(Framebuffer* framebuffer) {
	framebuffer->fill_rect = NULL;
	framebuffer->blit_rect = NULL;
	if (stuck) {
		return;
	}
	if (filler != NULL) {
		ppa_unregister_client(filler);
		filler = NULL;
	}
	if (turner != NULL) {
		ppa_unregister_client(turner);
		turner = NULL;
	}
	for (unsigned int i = 0; i < TILES; i++) {
		heap_caps_free(tiles[i]);
		tiles[i] = NULL;
	}
	if (filled != NULL) {
		vSemaphoreDelete(filled);
		filled = NULL;
	}
	if (vacant != NULL) {
		vSemaphoreDelete(vacant);
		vacant = NULL;
	}
}
