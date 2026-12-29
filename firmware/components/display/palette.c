#include "palette.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_private/dma2d.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hal/ppa_ll.h"
#include "soc/dma2d_channel.h"

enum {
	COLORS = 256,
	COLOR_L8 = 4,
	LEAST_PIXELS = 16384,
	LATE_US = 100000,
	LIST_BYTES = 128,
	LIST_ALIGNMENT = 64,
	BURST = 128
};

typedef struct {
	dma2d_descriptor_t picture;
	dma2d_descriptor_t cover;
	dma2d_descriptor_t output;
	uint8_t unused[LIST_BYTES - 3 * sizeof(dma2d_descriptor_t)];
} List;

_Static_assert(sizeof(List) == LIST_BYTES, "the list fills whole cache lines");

static const char* const tag = "display";
static dma2d_pool_handle_t pool;
static dma2d_trans_t* transaction;
static List* list;
static SemaphoreHandle_t finished;
static EXT_RAM_BSS_ATTR uint16_t loaded[COLORS];
static FramebufferIndexed picture;
static size_t stride;
static int64_t started_us;
static atomic_bool converting;

static bool IRAM_ATTR converted(dma2d_channel_handle_t channel,
								dma2d_event_data_t* event, void* context) {
	(void)channel;
	(void)event;
	(void)context;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(finished, &wake);
	return wake == pdTRUE;
}

static void prepare(dma2d_channel_handle_t channel, int peripheral,
					dma2d_descriptor_t* first) {
	const dma2d_trigger_t trigger = {.periph = DMA2D_TRIG_PERIPH_PPA_BLEND,
									 .periph_sel_id = peripheral};
	const dma2d_transfer_ability_t ability = {
		.desc_burst_en = true,
		.data_burst_length = BURST,
		.access_ext_mem = true,
		.mb_size = DMA2D_MACRO_BLOCK_SIZE_NONE};
	dma2d_connect(channel, &trigger);
	dma2d_set_transfer_ability(channel, &ability);
	dma2d_set_desc_addr(channel, (intptr_t)first);
}

static void configure(void) {
	color_pixel_rgb888_data_t low = {.r = 0xff, .g = 0xff, .b = 0xff};
	color_pixel_rgb888_data_t high = {0};
	ppa_dev_t* ppa = PPA_LL_GET_HW;
	ppa->blend_color_mode.blend0_rx_cm = COLOR_L8;
	ppa_ll_blend_enable_rx_bg_byte_swap(ppa, false);
	ppa_ll_blend_enable_rx_bg_rgb_swap(ppa, false);
	ppa_ll_blend_configure_rx_bg_alpha(ppa, PPA_ALPHA_FIX_VALUE, 0xff);
	ppa_ll_blend_set_rx_fg_color_mode(ppa, PPA_BLEND_COLOR_MODE_A4);
	ppa_ll_blend_set_rx_fg_fix_rgb(ppa, &high);
	ppa_ll_blend_enable_rx_fg_byte_swap(ppa, false);
	ppa_ll_blend_enable_rx_fg_rgb_swap(ppa, false);
	ppa_ll_blend_configure_rx_fg_alpha(ppa, PPA_ALPHA_FIX_VALUE, 0);
	ppa_ll_blend_set_tx_color_mode(ppa, PPA_BLEND_COLOR_MODE_RGB565);
	ppa_ll_blend_set_block_size(ppa, picture.width, picture.height);
	ppa_ll_blend_configure_rx_bg_ck_range(ppa, &low, &high);
	ppa_ll_blend_configure_rx_fg_ck_range(ppa, &low, &high);
	ppa_ll_blend_set_ck_default_rgb(ppa, &high);
	ppa_ll_blend_enable_ck_fg_bg_reverse(ppa, false);
}

static bool picked(uint32_t count, const dma2d_trans_channel_info_t* channels,
				   void* context) {
	(void)context;
	dma2d_channel_handle_t output = NULL;
	dma2d_channel_handle_t layers[2] = {NULL, NULL};
	unsigned int read = 0;
	for (uint32_t i = 0; i < count; i++) {
		if (channels[i].dir == DMA2D_CHANNEL_DIRECTION_RX) {
			output = channels[i].chan;
		} else {
			layers[read++] = channels[i].chan;
		}
	}
	ppa_ll_blend_reset(PPA_LL_GET_HW);
	prepare(layers[0], SOC_DMA2D_TRIG_PERIPH_PPA_BLEND_BG_TX, &list->picture);
	prepare(layers[1], SOC_DMA2D_TRIG_PERIPH_PPA_BLEND_FG_TX, &list->cover);
	prepare(output, SOC_DMA2D_TRIG_PERIPH_PPA_BLEND_RX, &list->output);
	dma2d_rx_event_callbacks_t events = {.on_recv_eof = converted};
	dma2d_register_rx_event_callbacks(output, &events, NULL);
	dma2d_start(layers[0]);
	dma2d_start(layers[1]);
	dma2d_start(output);
	configure();
	ppa_ll_blend_start(PPA_LL_GET_HW, PPA_LL_BLEND_TRANS_MODE_BYPASS_BLEND);
	return false;
}

static void load(const uint16_t* colors) {
	if (memcmp(loaded, colors, sizeof(loaded)) == 0) {
		return;
	}
	memcpy(loaded, colors, sizeof(loaded));
	for (unsigned int i = 0; i < COLORS; i++) {
		const uint32_t pixel = colors[i];
		ppa_ll_blend_wr_rx_bg_clut_data_by_mem(
			PPA_LL_GET_HW, i,
			0xff000000U | (pixel & 0xf800U) << 8 | (pixel & 0x07e0U) << 5 |
				(pixel & 0x001fU) << 3);
	}
}

static size_t span(size_t line) {
	return (picture.height - 1U) * line + picture.width;
}

static esp_err_t write_back(void) {
	const esp_err_t result = esp_cache_msync(
		(void*)(uintptr_t)picture.from, span(picture.from_stride),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	return result != ESP_OK
			   ? result
			   : esp_cache_msync(picture.to, span(stride) * sizeof(*picture.to),
								 ESP_CACHE_MSYNC_FLAG_DIR_C2M |
									 ESP_CACHE_MSYNC_FLAG_INVALIDATE |
									 ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

static dma2d_descriptor_t descriptor(const void* pixels, size_t line,
									 unsigned int depth) {
	return (dma2d_descriptor_t){.owner = DMA2D_DESCRIPTOR_BUFFER_OWNER_DMA,
								.suc_eof = 1,
								.dma2d_en = 1,
								.hb_length = picture.width,
								.vb_size = picture.height,
								.ha_length = line,
								.va_size = picture.height,
								.pbyte = depth,
								.mode = DMA2D_DESCRIPTOR_BLOCK_RW_MODE_SINGLE,
								.buffer = (void*)(uintptr_t)pixels};
}

static esp_err_t start(void) {
	static const dma2d_trans_config_t job = {
		.tx_channel_num = 2, .rx_channel_num = 1, .on_job_picked = picked};
	esp_err_t result = write_back();
	if (result != ESP_OK) {
		return result;
	}
	list->picture = descriptor(picture.from, picture.from_stride,
							   DMA2D_DESCRIPTOR_PBYTE_1B0_PER_PIXEL);
	list->cover = descriptor(picture.from, picture.from_stride * 2U,
							 DMA2D_DESCRIPTOR_PBYTE_0B5_PER_PIXEL);
	list->output =
		descriptor(picture.to, stride, DMA2D_DESCRIPTOR_PBYTE_2B0_PER_PIXEL);
	result = esp_cache_msync(
		list, sizeof(*list),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
	return result == ESP_OK ? dma2d_enqueue(pool, &job, transaction) : result;
}

static bool convert(Framebuffer* framebuffer,
					const FramebufferIndexed* wanted) {
	const unsigned int odd = (uintptr_t)wanted->to / sizeof(*wanted->to) % 2U;
	picture = *wanted;
	picture.from -= odd;
	picture.to -= odd;
	picture.width = (wanted->width + odd + 1U) & ~1U;
	if (picture.width * picture.height < LEAST_PIXELS) {
		return false;
	}
	stride = framebuffer->stride;
	load(wanted->colors);
	started_us = esp_timer_get_time();
	if (start() != ESP_OK) {
		return false;
	}
	atomic_store(&converting, true);
	framebuffer->listener(framebuffer->listener_context);
	return true;
}

static void read_back(void) {
	const uintptr_t line = CONFIG_CACHE_L2_CACHE_LINE_SIZE;
	const uintptr_t first = (uintptr_t)picture.to & ~(line - 1U);
	const uintptr_t end =
		((uintptr_t)(picture.to + span(stride)) + line - 1U) & ~(line - 1U);
	(void)esp_cache_msync((void*)first, end - first,
						  ESP_CACHE_MSYNC_FLAG_DIR_M2C);
}

static void convert_by_cpu(void) {
	for (unsigned int y = 0; y < picture.height; y++) {
		const uint8_t* from = picture.from + y * picture.from_stride;
		uint16_t* to = picture.to + y * stride;
		for (unsigned int x = 0; x < picture.width; x++) {
			to[x] = loaded[from[x]];
		}
	}
}

bool palette_finish(Framebuffer* framebuffer, unsigned int timeout_ms) {
	if (!atomic_load(&converting)) {
		return true;
	}
	const bool done =
		xSemaphoreTake(finished, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
	bool yield = false;
	if (!done && (esp_timer_get_time() - started_us < LATE_US ||
				  dma2d_force_end(transaction, &yield) != ESP_OK)) {
		return false;
	}
	read_back();
	if (!done) {
		framebuffer->convert = NULL;
		ESP_LOGE(tag, "Colors stay on the CPU: %ux%u never finished",
				 picture.width, picture.height);
		convert_by_cpu();
	}
	atomic_store(&converting, false);
	framebuffer_draw_end_vga(framebuffer, 0, 0, (int)picture.shown_width,
							 (int)picture.shown_height, false, picture.bands);
	return true;
}

esp_err_t palette_open(Framebuffer* framebuffer) {
	finished = xSemaphoreCreateBinary();
	list = heap_caps_aligned_calloc(LIST_ALIGNMENT, 1, sizeof(*list),
									MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
	transaction = heap_caps_calloc(1, dma2d_get_trans_elm_size(),
								   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	if (finished == NULL || list == NULL || transaction == NULL) {
		return ESP_ERR_NO_MEM;
	}
	const dma2d_pool_config_t config = {.pool_id = 0};
	const esp_err_t result = dma2d_acquire_pool(&config, &pool);
	if (result != ESP_OK) {
		return result;
	}
	ppa_ll_blend_enable_clut_mem(PPA_LL_GET_HW);
	ppa_ll_configure_clut_access_mode(PPA_LL_GET_HW, false);
	memset(loaded, 0xff, sizeof(loaded));
	framebuffer->convert = convert;
	return ESP_OK;
}

void palette_close(Framebuffer* framebuffer) {
	framebuffer->convert = NULL;
	if (pool != NULL) {
		dma2d_release_pool(pool);
		pool = NULL;
	}
	heap_caps_free(transaction);
	transaction = NULL;
	heap_caps_free(list);
	list = NULL;
	if (finished != NULL) {
		vSemaphoreDelete(finished);
		finished = NULL;
	}
}
