#include "pixel-repeat.h"

#include <string.h>

#include "driver/bitscrambler.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "pixel-stream.h"

BITSCRAMBLER_PROGRAM(repeat_six, "repeat6");

typedef PixelItem Item;

_Static_assert(sizeof(Item) == REPEAT_ITEM_BYTES,
			   "the account of the lists counts whole descriptors");

typedef struct {
	unsigned int room;
	Item* free;
	Item* last;
} ListEnd;

static const char* const tag = "display";
static RepeatRoom rooms[REPEAT_ROOMS];
static Item* first_read;
static Item* first_write;
static Item* last_write;
static bool ready;

bool pixel_repeat_ready(void) { return ready; }

uint16_t* pixel_repeat_source(uint16_t* frame) {
	return frame + (size_t)REPEAT_LINE * REPEAT_LINES -
		   (size_t)REPEAT_ACROSS * REPEAT_DOWN;
}

static Item* append(ListEnd* end, const void* buffer, unsigned int size,
					unsigned int length) {
	const RepeatRoom* room = &rooms[end->room];
	if ((uint8_t*)end->free == (uint8_t*)room->memory + room->bytes) {
		end->room = (end->room + 1U) % REPEAT_ROOMS;
		end->free = rooms[end->room].memory;
	}
	Item* item = end->free++;
	*item = (Item){.dw0 = {.size = size,
						   .length = length,
						   .owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA},
				   .buffer = (void*)(uintptr_t)buffer};
	if (end->last != NULL) {
		end->last->next = item;
	}
	end->last = item;
	return item;
}

static void list_writes(ListEnd* end, const uint16_t* frame) {
	const uint8_t* to = (const uint8_t*)frame;
	end->last = NULL;
	first_write = end->free;
	for (size_t left = REPEAT_FRAME_BYTES; left > 0;) {
		const size_t bytes =
			left < REPEAT_WRITE_BYTES ? left : REPEAT_WRITE_BYTES;
		last_write = append(end, to, bytes, 0);
		to += bytes;
		left -= bytes;
	}
}

static void list_reads(ListEnd* end, const uint16_t* turned) {
	const unsigned int bytes = REPEAT_DOWN * sizeof(*turned);
	end->last = NULL;
	first_read = append(end, turned, bytes, bytes);
	for (unsigned int line = 0; line < REPEAT_ACROSS; line++) {
		for (unsigned int i = 2; i < REPEAT_TIMES; i++) {
			append(end, turned, bytes, bytes);
		}
		const unsigned int joined =
			line + 1U < REPEAT_ACROSS ? 2U * bytes : bytes;
		append(end, turned, joined, joined);
		turned += REPEAT_DOWN;
	}
	end->last->dw0.suc_eof = 1;
}

esp_err_t pixel_repeat_prepare(uint16_t* frame) {
	ListEnd end = {.free = rooms[0].memory};
	list_writes(&end, frame);
	list_reads(&end, pixel_repeat_source(frame));
	for (unsigned int i = 0; i < REPEAT_ROOMS; i++) {
		const esp_err_t result = esp_cache_msync(
			rooms[i].memory, rooms[i].bytes,
			ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

esp_err_t pixel_repeat_open(const RepeatRoom list_rooms[REPEAT_ROOMS]) {
	memcpy(rooms, list_rooms, sizeof(rooms));
	ESP_RETURN_ON_ERROR(pixel_stream_open(repeat_six), tag, "stream");
	ready = true;
	return ESP_OK;
}

esp_err_t pixel_repeat_run(void) {
	return pixel_stream_run(first_read, first_write, last_write);
}

void pixel_repeat_close(void) {
	ready = false;
	pixel_stream_close();
}
