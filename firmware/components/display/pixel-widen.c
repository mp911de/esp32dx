#include "pixel-widen.h"

#include "driver/bitscrambler.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "pixel-stream.h"

BITSCRAMBLER_PROGRAM(repeat_three, "repeat3");

enum {
	WRITE_BYTES = 4032,
	WRITES = (WIDEN_DOWN * WIDEN_ROW_BYTES + WRITE_BYTES - 1) / WRITE_BYTES,
	READS = WIDEN_DOWN * WIDEN_TIMES,
	LIST_ALIGNMENT = 64
};

typedef struct {
	_Alignas(LIST_ALIGNMENT) PixelItem reads[READS];
	PixelItem writes[WRITES];
} List;

static const char* const tag = "display";
static List* list;
static bool ready;

bool pixel_widen_ready(void) { return ready; }

static void list_reads(const uint16_t* pixels, size_t stride,
					   unsigned int rows) {
	const unsigned int count = rows * WIDEN_TIMES;
	for (unsigned int i = 0; i < count; i++) {
		const bool last = i + 1U == count;
		list->reads[i] = (PixelItem){
			.dw0 = {.size = WIDEN_ACROSS * sizeof(*pixels),
					.length = WIDEN_ACROSS * sizeof(*pixels),
					.suc_eof = last,
					.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA},
			.buffer = (void*)(uintptr_t)(pixels + i / WIDEN_TIMES * stride),
			.next = last ? NULL : &list->reads[i + 1U]};
	}
}

static const PixelItem* list_writes(uint16_t* to, size_t bytes) {
	PixelItem* item = list->writes;
	for (size_t at = 0; at < bytes; at += WRITE_BYTES) {
		const size_t left = bytes - at;
		const bool last = left <= WRITE_BYTES;
		item = &list->writes[at / WRITE_BYTES];
		*item = (PixelItem){.dw0 = {.size = last ? left : WRITE_BYTES,
									.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA},
							.buffer = (uint8_t*)to + at,
							.next = last ? NULL : item + 1};
	}
	return item;
}

esp_err_t pixel_widen(const uint16_t* pixels, size_t stride, unsigned int top,
					  unsigned int rows, uint16_t* to) {
	const size_t bytes = (size_t)rows * WIDEN_ROW_BYTES;
	pixels += top * stride;
	to += (size_t)top * WIDEN_LINE * WIDEN_TIMES;
	list_reads(pixels, stride, rows);
	const PixelItem* last = list_writes(to, bytes);
	ESP_RETURN_ON_ERROR(esp_cache_msync(list, sizeof(*list),
										ESP_CACHE_MSYNC_FLAG_DIR_C2M |
											ESP_CACHE_MSYNC_FLAG_INVALIDATE),
						tag, "list");
	ESP_RETURN_ON_ERROR(
		esp_cache_msync(
			(void*)(uintptr_t)pixels,
			((rows - 1U) * stride + WIDEN_ACROSS) * sizeof(*pixels),
			ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED),
		tag, "picture");
	ESP_RETURN_ON_ERROR(esp_cache_msync(to, bytes,
										ESP_CACHE_MSYNC_FLAG_DIR_C2M |
											ESP_CACHE_MSYNC_FLAG_INVALIDATE),
						tag, "room");
	return pixel_stream_run(list->reads, list->writes, last);
}

esp_err_t pixel_widen_open(void) {
	list = heap_caps_aligned_calloc(LIST_ALIGNMENT, 1, sizeof(*list),
									MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
	if (list == NULL) {
		return ESP_ERR_NO_MEM;
	}
	ESP_RETURN_ON_ERROR(pixel_stream_open(repeat_three), tag, "stream");
	ready = true;
	return ESP_OK;
}

void pixel_widen_close(void) {
	ready = false;
	pixel_stream_close();
	heap_caps_free(list);
	list = NULL;
}
