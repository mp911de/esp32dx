#include "block-copy.h"

#include <stdatomic.h>

#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hal/cache_ll.h"
#include "hal/dma2d_ll.h"
#include "hal/dma2d_periph.h"
#include "soc/dma2d_channel.h"

typedef struct {
	dma2d_descriptor_t read[BLOCK_COPIES];
	dma2d_descriptor_t write[BLOCK_COPIES];
} Chain;

typedef struct {
	uint32_t size;
	uint32_t line;
	uint32_t place;
	const void* pixels;
	dma2d_descriptor_t* next;
	uint32_t unused;
} Item;

typedef struct {
	Item read[BLOCK_COPIES];
	Item write[BLOCK_COPIES];
} Items;

_Static_assert(sizeof(Items) == sizeof(Chain), "an item is a descriptor");

enum { CHAIN_ALIGNMENT = 64, CHAIN_BYTES = 1152, BURST = 64 };

_Static_assert(sizeof(Chain) == CHAIN_BYTES &&
				   CHAIN_BYTES % CHAIN_ALIGNMENT == 0,
			   "the descriptors fill whole cache lines");

static dma2d_pool_handle_t pool;
static dma2d_trans_t* transaction;
static Chain* chain;
static volatile Items* items;
static unsigned int ended;
static SemaphoreHandle_t finished;
static bool copying;

typedef struct {
	void* group;
	int id;
} ChannelHead;

static dma2d_channel_handle_t held_from;
static dma2d_channel_handle_t held_to;
static volatile int held_id = -1;
static intr_handle_t interrupts[DMA2D_LL_GET(RX_CHANS_PER_INST)];

static void IRAM_ATTR held_copied(void* context) {
	const int id = (int)(intptr_t)context;
	dma2d_dev_t* device = DMA2D_LL_GET_HW(0);
	const uint32_t status = dma2d_ll_rx_get_interrupt_status(device, id);
	if (id != held_id || (status & DMA2D_LL_EVENT_RX_SUC_EOF) == 0) {
		return;
	}
	dma2d_ll_rx_clear_interrupt_status(device, id, UINT32_MAX);
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(finished, &wake);
	if (wake == pdTRUE) {
		portYIELD_FROM_ISR();
	}
}

bool block_copy_pending(void) { return copying; }

bool block_copy_wait(unsigned int timeout_ms) {
	if (copying &&
		xSemaphoreTake(finished, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
		copying = false;
	}
	return !copying;
}

void block_copy_prepare(dma2d_channel_handle_t channel, int peripheral,
						uint32_t burst) {
	const dma2d_trigger_t trigger = {.periph = DMA2D_TRIG_PERIPH_M2M,
									 .periph_sel_id = peripheral};
	dma2d_connect(channel, &trigger);
	const dma2d_transfer_ability_t ability = {
		.desc_burst_en = true,
		.data_burst_length = burst,
		.access_ext_mem = true,
		.mb_size = DMA2D_MACRO_BLOCK_SIZE_NONE};
	dma2d_set_transfer_ability(channel, &ability);
	const dma2d_csc_config_t plain = {
		.pre_scramble = DMA2D_SCRAMBLE_ORDER_BYTE2_1_0,
		.post_scramble = DMA2D_SCRAMBLE_ORDER_BYTE2_1_0};
	dma2d_configure_color_space_conversion(channel, &plain);
}

static bool taken(uint32_t count, const dma2d_trans_channel_info_t* channels,
				  void* context) {
	(void)context;
	(void)count;
	const unsigned int read =
		channels[0].dir == DMA2D_CHANNEL_DIRECTION_TX ? 0 : 1;
	held_from = channels[read].chan;
	held_to = channels[1U - read].chan;
	block_copy_prepare(held_from, SOC_DMA2D_TRIG_PERIPH_M2M_TX, BURST);
	block_copy_prepare(held_to, SOC_DMA2D_TRIG_PERIPH_M2M_RX, BURST);
	held_id = ((const ChannelHead*)held_to)->id;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(finished, &wake);
	return wake == pdTRUE;
}

esp_err_t block_copy_hold(void) {
	static const dma2d_trans_config_t job = {
		.tx_channel_num = 1,
		.rx_channel_num = 1,
		.channel_flags = DMA2D_CHANNEL_FUNCTION_FLAG_SIBLING,
		.on_job_picked = taken};
	if (held_id >= 0) {
		return ESP_OK;
	}
	const esp_err_t result = dma2d_enqueue(pool, &job, transaction);
	if (result != ESP_OK) {
		return result;
	}
	copying = true;
	return block_copy_wait(BLOCK_COPY_TIMEOUT_MS) ? ESP_OK : ESP_ERR_TIMEOUT;
}

void block_copy_release(void) {
	if (held_id < 0 || copying) {
		return;
	}
	bool yield = false;
	held_id = -1;
	(void)dma2d_force_end(transaction, &yield);
}

static void start_held(void) {
	dma2d_dev_t* device = DMA2D_LL_GET_HW(0);
	dma2d_ll_rx_clear_interrupt_status(device, held_id, UINT32_MAX);
	dma2d_set_desc_addr(held_to, (intptr_t)chain->write);
	dma2d_set_desc_addr(held_from, (intptr_t)chain->read);
	dma2d_ll_rx_enable_interrupt(device, held_id, DMA2D_LL_EVENT_RX_SUC_EOF,
								 true);
	dma2d_ll_rx_start(device, held_id);
	dma2d_start(held_from);
}

static uint32_t block_size(const BlockCopy* copy, bool last) {
	return copy->height | copy->width << 14 | 1U << 29 |
		   (last ? 1U << 30 : 0U) |
		   (uint32_t)DMA2D_DESCRIPTOR_BUFFER_OWNER_DMA << 31;
}

static uint32_t block_line(const BlockCopy* copy, unsigned int stride) {
	return copy->height | stride << 14 |
		   (uint32_t)DMA2D_DESCRIPTOR_PBYTE_2B0_PER_PIXEL << 28;
}

static void link_items(void) {
	for (unsigned int i = 0; i + 1U < BLOCK_COPIES; i++) {
		items->read[i].next = &chain->read[i + 1U];
		items->write[i].next = &chain->write[i + 1U];
	}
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
	const esp_err_t result = esp_cache_msync(
		chain, sizeof(*chain),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
	if (result != ESP_OK) {
		return result;
	}
	items = (volatile Items*)CACHE_LL_L2MEM_NON_CACHE_ADDR(chain);
	link_items();
	ended = BLOCK_COPIES - 1U;
	const dma2d_pool_config_t config = {.pool_id = 0};
	const esp_err_t acquired = dma2d_acquire_pool(&config, &pool);
	for (int i = 0; acquired == ESP_OK && i < DMA2D_LL_GET(RX_CHANS_PER_INST);
		 i++) {
		const esp_intr_alloc_info_t info = {
			.source = dma2d_periph_signals.groups[0].rx_irq_id[i],
			.flags = ESP_INTR_FLAG_SHARED_PRIVATE | ESP_INTR_FLAG_LOWMED,
			.intrstatusreg = (uint32_t)dma2d_ll_rx_get_interrupt_status_reg(
				DMA2D_LL_GET_HW(0), i),
			.intrstatusmask = DMA2D_LL_RX_EVENT_MASK,
			.handler = held_copied,
			.arg = (void*)(intptr_t)i,
			.bind_by.name = dma2d_periph_signals.groups[0].module_name};
		const esp_err_t shared = esp_intr_alloc_info(&info, &interrupts[i]);
		if (shared != ESP_OK) {
			return shared;
		}
	}
	return acquired;
}

esp_err_t block_copy_start(const BlockCopy* copies, unsigned int count) {
	if (held_id < 0) {
		return ESP_ERR_INVALID_STATE;
	}
	if (count == 0 || count > BLOCK_COPIES) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!block_copy_wait(BLOCK_COPY_TIMEOUT_MS)) {
		return ESP_ERR_TIMEOUT;
	}
	if (ended + 1U < BLOCK_COPIES) {
		items->read[ended].next = &chain->read[ended + 1U];
		items->write[ended].next = &chain->write[ended + 1U];
	}
	ended = count - 1U;
	items->read[ended].next = NULL;
	items->write[ended].next = NULL;
	for (unsigned int i = 0; i < count; i++) {
		const BlockCopy* copy = &copies[i];
		const uint32_t size = block_size(copy, i == ended);
		items->read[i].size = size;
		items->read[i].line = block_line(copy, copy->from_stride);
		items->read[i].pixels = copy->from;
		items->write[i].size = size;
		items->write[i].line = block_line(copy, copy->to_stride);
		items->write[i].pixels = copy->to;
	}
	atomic_thread_fence(memory_order_seq_cst);
	start_held();
	copying = true;
	return ESP_OK;
}

void block_copy_close(void) {
	for (int i = 0; i < DMA2D_LL_GET(RX_CHANS_PER_INST); i++) {
		if (interrupts[i] != NULL) {
			(void)esp_intr_free(interrupts[i]);
			interrupts[i] = NULL;
		}
	}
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
