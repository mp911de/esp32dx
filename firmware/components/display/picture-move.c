#include "picture-move.h"

#include <stdlib.h>
#include <string.h>

#include "block-copy.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "soc/dma2d_channel.h"

enum {
	PIECES = 64,
	LEAST_BYTES = 65536,
	LIST_ALIGNMENT = 64,
	BURST = 128,
	TIMEOUT_MS = 200
};

typedef struct {
	dma2d_descriptor_t read[PIECES];
	dma2d_descriptor_t write[PIECES];
} List;

typedef struct {
	uint16_t* pixels;
	size_t stride;
	unsigned int width;
	unsigned int height;
	ptrdiff_t rows;
	ptrdiff_t columns;
} Block;

_Static_assert(sizeof(List) % LIST_ALIGNMENT == 0,
			   "the list fills whole cache lines");

static const char* const tag = "display";
static dma2d_pool_handle_t pool;
static dma2d_trans_t* transaction;
static List* list;
static SpareFrame spare;
static SemaphoreHandle_t finished;

static bool IRAM_ATTR moved(dma2d_channel_handle_t channel,
							dma2d_event_data_t* event, void* context) {
	(void)channel;
	(void)event;
	(void)context;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(finished, &wake);
	return wake == pdTRUE;
}

static bool picked(uint32_t count, const dma2d_trans_channel_info_t* channels,
				   void* context) {
	(void)count;
	(void)context;
	const unsigned int read =
		channels[0].dir == DMA2D_CHANNEL_DIRECTION_TX ? 0 : 1;
	dma2d_channel_handle_t from = channels[read].chan;
	dma2d_channel_handle_t to = channels[1U - read].chan;
	block_copy_prepare(from, SOC_DMA2D_TRIG_PERIPH_M2M_TX, BURST);
	block_copy_prepare(to, SOC_DMA2D_TRIG_PERIPH_M2M_RX, BURST);
	dma2d_set_desc_addr(from, (intptr_t)list->read);
	dma2d_set_desc_addr(to, (intptr_t)list->write);
	dma2d_rx_event_callbacks_t events = {.on_recv_eof = moved};
	dma2d_register_rx_event_callbacks(to, &events, NULL);
	dma2d_start(to);
	dma2d_start(from);
	return false;
}

static dma2d_descriptor_t descriptor(uint16_t* pixels, size_t stride,
									 unsigned int width, unsigned int height,
									 dma2d_descriptor_t* next) {
	return (dma2d_descriptor_t){.owner = DMA2D_DESCRIPTOR_BUFFER_OWNER_DMA,
								.suc_eof = next == NULL,
								.dma2d_en = 1,
								.hb_length = width,
								.vb_size = height,
								.ha_length = stride,
								.va_size = height,
								.pbyte = DMA2D_DESCRIPTOR_PBYTE_2B0_PER_PIXEL,
								.mode = DMA2D_DESCRIPTOR_BLOCK_RW_MODE_SINGLE,
								.buffer = pixels,
								.next = next};
}

static esp_err_t sync(const uint16_t* pixels, size_t count, int flags) {
	const uintptr_t line = CONFIG_CACHE_L2_CACHE_LINE_SIZE;
	const uintptr_t first = (uintptr_t)pixels & ~(line - 1U);
	const uintptr_t end =
		((uintptr_t)(pixels + count) + line - 1U) & ~(line - 1U);
	return esp_cache_msync((void*)first, end - first, flags);
}

static Block block_of(const Framebuffer* framebuffer, FramebufferRect to, int x,
					  int y) {
	if (!framebuffer_panel_granted(framebuffer)) {
		return (Block){
			.pixels = framebuffer->canvas + to.y * framebuffer->stride + to.x,
			.stride = framebuffer->stride,
			.width = to.width,
			.height = to.height,
			.rows = y,
			.columns = x};
	}
	const ptrdiff_t across = framebuffer->panel.across;
	const ptrdiff_t down = framebuffer->panel.down;
	const ptrdiff_t left =
		(ptrdiff_t)(across < 0 ? to.x + to.width - 1U : to.x);
	const ptrdiff_t top = (ptrdiff_t)(down < 0 ? to.y + to.height - 1U : to.y);
	uint16_t* pixels = framebuffer->panel.origin + left * across + top * down;
	const int beside = across < 0 ? -x : x;
	const int below = down < 0 ? -y : y;
	const bool turned = labs(across) > labs(down);
	return (Block){.pixels = pixels,
				   .stride = (size_t)labs(turned ? across : down),
				   .width = turned ? to.height : to.width,
				   .height = turned ? to.width : to.height,
				   .rows = turned ? beside : below,
				   .columns = turned ? below : beside};
}

static void copy(const Block* block, ptrdiff_t source) {
	for (unsigned int i = 0; i < block->height; i++) {
		const unsigned int row = block->rows < 0 ? block->height - 1U - i : i;
		uint16_t* pixels = block->pixels + row * block->stride;
		memmove(pixels, pixels + source, block->width * sizeof(*pixels));
	}
}

static void plan_bands(const Block* block, ptrdiff_t source,
					   unsigned int band) {
	unsigned int count = 0;
	for (unsigned int end = block->height; end > 0; count++) {
		const unsigned int height = end < band ? end : band;
		end -= height;
		uint16_t* pixels = block->pixels + end * block->stride;
		const bool more = end > 0;
		list->read[count] =
			descriptor(pixels + source, block->stride, block->width, height,
					   more ? &list->read[count + 1U] : NULL);
		list->write[count] =
			descriptor(pixels, block->stride, block->width, height,
					   more ? &list->write[count + 1U] : NULL);
	}
}

static void plan_detour(const Block* block, ptrdiff_t source,
						uint16_t* between) {
	list->read[0] = descriptor(block->pixels + source, block->stride,
							   block->width, block->height, &list->read[1]);
	list->write[0] = descriptor(between, block->stride, block->width,
								block->height, &list->write[1]);
	list->read[1] =
		descriptor(between, block->stride, block->width, block->height, NULL);
	list->write[1] = descriptor(block->pixels, block->stride, block->width,
								block->height, NULL);
}

static bool transfer(Framebuffer* framebuffer, const Block* block,
					 ptrdiff_t source) {
	static const dma2d_trans_config_t job = {
		.tx_channel_num = 1,
		.rx_channel_num = 1,
		.channel_flags = DMA2D_CHANNEL_FUNCTION_FLAG_SIBLING,
		.on_job_picked = picked};
	const uint16_t* first = source < 0 ? block->pixels + source : block->pixels;
	const size_t span = (block->height - 1U) * block->stride + block->width;
	const int out =
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE;
	if (sync(first, span + (size_t)labs(source), out) != ESP_OK ||
		esp_cache_msync(list, sizeof(*list), out) != ESP_OK ||
		dma2d_enqueue(pool, &job, transaction) != ESP_OK) {
		return false;
	}
	if (xSemaphoreTake(finished, pdMS_TO_TICKS(TIMEOUT_MS)) != pdTRUE) {
		framebuffer->move = NULL;
		ESP_LOGE(tag, "Moves stay on the CPU: %ux%u never finished",
				 block->width, block->height);
		if (dma2d_dequeue(pool, transaction) == ESP_OK) {
			return false;
		}
		bool yield = false;
		(void)dma2d_force_end(transaction, &yield);
	}
	(void)sync(block->pixels, span, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
	return true;
}

static void move(Framebuffer* framebuffer, FramebufferRect to, int x, int y) {
	const Block block = block_of(framebuffer, to, x, y);
	const ptrdiff_t source =
		block.rows * (ptrdiff_t)block.stride + block.columns;
	const unsigned int band =
		block.rows < 0 ? (unsigned int)-block.rows : block.height;
	const bool inside_rows = block.rows == 0 && block.columns < 0;
	bool done = false;
	if (block.width * block.height * sizeof(uint16_t) >= LEAST_BYTES) {
		if (!inside_rows && block.height <= band * PIECES) {
			plan_bands(&block, source, band);
			done = transfer(framebuffer, &block, source);
		} else {
			uint16_t* between = spare.borrow();
			if (between != NULL) {
				plan_detour(&block, source, between);
				done = transfer(framebuffer, &block, source);
				spare.give_back();
			}
		}
	}
	if (!done) {
		copy(&block, source);
	}
}

esp_err_t picture_move_open(Framebuffer* framebuffer, SpareFrame hidden) {
	spare = hidden;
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
	if (result == ESP_OK) {
		framebuffer->move = move;
	}
	return result;
}

void picture_move_close(Framebuffer* framebuffer) {
	framebuffer->move = NULL;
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
