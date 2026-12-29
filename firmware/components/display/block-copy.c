#include "block-copy.h"

#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_private/dma2d.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "soc/dma2d_channel.h"

typedef struct {
	dma2d_descriptor_t read[BLOCK_COPIES];
	dma2d_descriptor_t write[BLOCK_COPIES];
} Chain;

enum { CHAIN_ALIGNMENT = 64, CHAIN_BYTES = 384, BURST = 64 };

_Static_assert(sizeof(Chain) == CHAIN_BYTES &&
				   CHAIN_BYTES % CHAIN_ALIGNMENT == 0,
			   "the descriptors fill whole cache lines");

static dma2d_pool_handle_t pool;
static dma2d_trans_t* transaction;
static Chain* chain;
static SemaphoreHandle_t finished;
static bool copying;

bool block_copy_pending(void) { return copying; }

static bool IRAM_ATTR copied(dma2d_channel_handle_t channel,
							 dma2d_event_data_t* event, void* context) {
	(void)channel;
	(void)event;
	(void)context;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(finished, &wake);
	return wake == pdTRUE;
}

bool block_copy_wait(unsigned int timeout_ms) {
	if (copying &&
		xSemaphoreTake(finished, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
		copying = false;
	}
	return !copying;
}

static void prepare(dma2d_channel_handle_t channel, int peripheral) {
	const dma2d_trigger_t trigger = {.periph = DMA2D_TRIG_PERIPH_M2M,
									 .periph_sel_id = peripheral};
	dma2d_connect(channel, &trigger);
	const dma2d_transfer_ability_t ability = {
		.desc_burst_en = true,
		.data_burst_length = BURST,
		.access_ext_mem = true,
		.mb_size = DMA2D_MACRO_BLOCK_SIZE_NONE};
	dma2d_set_transfer_ability(channel, &ability);
	const dma2d_csc_config_t plain = {
		.pre_scramble = DMA2D_SCRAMBLE_ORDER_BYTE2_1_0,
		.post_scramble = DMA2D_SCRAMBLE_ORDER_BYTE2_1_0};
	dma2d_configure_color_space_conversion(channel, &plain);
}

static bool picked(uint32_t count, const dma2d_trans_channel_info_t* channels,
				   void* context) {
	(void)context;
	const unsigned int read =
		channels[0].dir == DMA2D_CHANNEL_DIRECTION_TX ? 0 : 1;
	(void)count;
	dma2d_channel_handle_t from = channels[read].chan;
	dma2d_channel_handle_t to = channels[1U - read].chan;
	prepare(from, SOC_DMA2D_TRIG_PERIPH_M2M_TX);
	prepare(to, SOC_DMA2D_TRIG_PERIPH_M2M_RX);
	dma2d_rx_event_callbacks_t events = {.on_recv_eof = copied};
	dma2d_register_rx_event_callbacks(to, &events, NULL);
	dma2d_set_desc_addr(to, (intptr_t)chain->write);
	dma2d_set_desc_addr(from, (intptr_t)chain->read);
	dma2d_start(to);
	dma2d_start(from);
	return false;
}

static dma2d_descriptor_t descriptor(const BlockCopy* copy, void* pixels,
									 unsigned int stride,
									 dma2d_descriptor_t* next) {
	return (dma2d_descriptor_t){
		.owner = DMA2D_DESCRIPTOR_BUFFER_OWNER_DMA,
		.suc_eof = next == NULL,
		.dma2d_en = 1,
		.hb_length = copy->width,
		.vb_size = copy->height,
		.ha_length = stride,
		.va_size = copy->height,
		.pbyte = dma2d_desc_pixel_format_to_pbyte_value(ESP_COLOR_FOURCC_RGB16),
		.mode = DMA2D_DESCRIPTOR_BLOCK_RW_MODE_SINGLE,
		.buffer = pixels,
		.next = next};
}

esp_err_t block_copy_open(void) {
	finished = xSemaphoreCreateBinary();
	chain = heap_caps_aligned_calloc(CHAIN_ALIGNMENT, 1, sizeof(*chain),
									 MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
	transaction = heap_caps_calloc(1, dma2d_get_trans_elm_size(),
								   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	if (finished == NULL || chain == NULL || transaction == NULL) {
		return ESP_ERR_NO_MEM;
	}
	const dma2d_pool_config_t config = {.pool_id = 0};
	return dma2d_acquire_pool(&config, &pool);
}

esp_err_t block_copy_start(const BlockCopy* copies, unsigned int count) {
	static const dma2d_trans_config_t job = {
		.tx_channel_num = 1,
		.rx_channel_num = 1,
		.channel_flags = DMA2D_CHANNEL_FUNCTION_FLAG_SIBLING,
		.on_job_picked = picked};
	if (count == 0 || count > BLOCK_COPIES) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!block_copy_wait(BLOCK_COPY_TIMEOUT_MS)) {
		return ESP_ERR_TIMEOUT;
	}
	for (unsigned int i = 0; i < count; i++) {
		const BlockCopy* copy = &copies[i];
		const bool last = i + 1U == count;
		chain->read[i] =
			descriptor(copy, (void*)(uintptr_t)copy->from, copy->from_stride,
					   last ? NULL : &chain->read[i + 1U]);
		chain->write[i] = descriptor(copy, copy->to, copy->to_stride,
									 last ? NULL : &chain->write[i + 1U]);
	}
	esp_err_t result = esp_cache_msync(
		chain, sizeof(*chain),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
	if (result == ESP_OK) {
		result = dma2d_enqueue(pool, &job, transaction);
		copying = result == ESP_OK;
	}
	return result;
}

void block_copy_close(void) {
	if (pool != NULL) {
		dma2d_release_pool(pool);
		pool = NULL;
	}
	heap_caps_free(transaction);
	transaction = NULL;
	heap_caps_free(chain);
	chain = NULL;
	if (finished != NULL) {
		vSemaphoreDelete(finished);
		finished = NULL;
	}
}
