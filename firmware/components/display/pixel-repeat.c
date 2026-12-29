#include "pixel-repeat.h"

#include <string.h>

#include "driver/bitscrambler.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_private/gdma.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hal/bitscrambler_ll.h"
#include "hal/bitscrambler_peri_select.h"
#include "hal/dma_types.h"
#include "hal/gdma_channel.h"

BITSCRAMBLER_PROGRAM(repeat_six, "repeat6");

enum { BURST = 32, TIMEOUT_MS = 200 };

typedef dma_descriptor_align8_t Item;

_Static_assert(sizeof(Item) == REPEAT_ITEM_BYTES,
			   "the account of the lists counts whole descriptors");

typedef struct {
	unsigned int room;
	Item* free;
	Item* last;
} ListEnd;

static const char* const tag = "display";
static bitscrambler_handle_t sender;
static bitscrambler_handle_t receiver;
static gdma_channel_handle_t read_channel;
static gdma_channel_handle_t write_channel;
static RepeatRoom rooms[REPEAT_ROOMS];
static Item* first_read;
static Item* first_write;
static Item* last_write;
static SemaphoreHandle_t finished;
static bool ready;

bool pixel_repeat_ready(void) { return ready; }

uint16_t* pixel_repeat_source(uint16_t* frame) {
	return frame + (size_t)REPEAT_LINE * REPEAT_LINES -
		   (size_t)REPEAT_ACROSS * REPEAT_DOWN;
}

static bool IRAM_ATTR received(gdma_channel_handle_t channel,
							   gdma_event_data_t* event, void* context) {
	(void)channel;
	(void)event;
	(void)context;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(finished, &wake);
	return wake == pdTRUE;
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

static esp_err_t open_channels(void) {
	const gdma_channel_alloc_config_t channels = {0};
	ESP_RETURN_ON_ERROR(
		gdma_new_axi_channel(&channels, &read_channel, &write_channel), tag,
		"GDMA channels");
	const gdma_trigger_t trigger = GDMA_MAKE_TRIGGER(GDMA_TRIG_PERIPH_LCD, 0);
	const gdma_strategy_config_t strategy = {.eof_till_data_popped = true};
	const gdma_strategy_config_t report = {.auto_update_desc = true,
										   .eof_till_data_popped = true};
	const gdma_transfer_config_t transfer = {.max_data_burst_size = BURST,
											 .access_ext_mem = true};
	ESP_RETURN_ON_ERROR(gdma_connect(write_channel, trigger), tag, "connect");
	ESP_RETURN_ON_ERROR(gdma_connect(read_channel, trigger), tag, "connect");
	ESP_RETURN_ON_ERROR(gdma_apply_strategy(write_channel, &report), tag,
						"strategy");
	ESP_RETURN_ON_ERROR(gdma_apply_strategy(read_channel, &strategy), tag,
						"strategy");
	ESP_RETURN_ON_ERROR(gdma_config_transfer(write_channel, &transfer), tag,
						"transfer");
	ESP_RETURN_ON_ERROR(gdma_config_transfer(read_channel, &transfer), tag,
						"transfer");
	gdma_rx_event_callbacks_t events = {.on_recv_eof = received};
	return gdma_register_rx_event_callbacks(write_channel, &events, NULL);
}

static esp_err_t open_scrambler(void) {
	const bitscrambler_config_t to_loop = {
		.dir = BITSCRAMBLER_DIR_TX,
		.attach_to = SOC_BITSCRAMBLER_ATTACH_LCD_CAM};
	const bitscrambler_config_t from_loop = {
		.dir = BITSCRAMBLER_DIR_RX,
		.attach_to = SOC_BITSCRAMBLER_ATTACH_LCD_CAM};
	ESP_RETURN_ON_ERROR(bitscrambler_new(&to_loop, &sender), tag, "sender");
	ESP_RETURN_ON_ERROR(bitscrambler_new(&from_loop, &receiver), tag,
						"receiver");
	ESP_RETURN_ON_ERROR(bitscrambler_enable(sender), tag, "enable");
	bitscrambler_ll_select_peripheral(BITSCRAMBLER_LL_GET_HW(0),
									  BITSCRAMBLER_DIR_RX,
									  SOC_BITSCRAMBLER_ATTACH_LCD_CAM);
	ESP_RETURN_ON_ERROR(bitscrambler_load_program(sender, repeat_six), tag,
						"program");
	bitscrambler_ll_enable_loopback(BITSCRAMBLER_LL_GET_HW(0), true);
	return ESP_OK;
}

esp_err_t pixel_repeat_open(const RepeatRoom list_rooms[REPEAT_ROOMS]) {
	memcpy(rooms, list_rooms, sizeof(rooms));
	finished = xSemaphoreCreateBinary();
	if (finished == NULL) {
		return ESP_ERR_NO_MEM;
	}
	ESP_RETURN_ON_ERROR(open_channels(), tag, "channels");
	ESP_RETURN_ON_ERROR(open_scrambler(), tag, "BitScrambler");
	ready = true;
	return ESP_OK;
}

static void stop(void) {
	(void)gdma_stop(write_channel);
	(void)gdma_stop(read_channel);
	(void)gdma_reset(write_channel);
	(void)gdma_reset(read_channel);
}

esp_err_t pixel_repeat_run(void) {
	stop();
	ESP_RETURN_ON_ERROR(bitscrambler_reset(sender), tag, "reset");
	(void)xSemaphoreTake(finished, 0);
	ESP_RETURN_ON_ERROR(gdma_start(write_channel, (intptr_t)first_write), tag,
						"start write");
	ESP_RETURN_ON_ERROR(gdma_start(read_channel, (intptr_t)first_read), tag,
						"start read");
	ESP_RETURN_ON_ERROR(bitscrambler_start(sender), tag, "start");
	if (xSemaphoreTake(finished, pdMS_TO_TICKS(TIMEOUT_MS)) != pdTRUE) {
		stop();
		(void)bitscrambler_reset(sender);
		return ESP_ERR_TIMEOUT;
	}
	return last_write->dw0.length == last_write->dw0.size
			   ? ESP_OK
			   : ESP_ERR_INVALID_SIZE;
}

void pixel_repeat_close(void) {
	ready = false;
	if (write_channel != NULL) {
		stop();
		(void)gdma_disconnect(write_channel);
		(void)gdma_disconnect(read_channel);
		(void)gdma_del_channel(write_channel);
		(void)gdma_del_channel(read_channel);
		write_channel = NULL;
		read_channel = NULL;
	}
	if (sender != NULL) {
		(void)bitscrambler_disable(sender);
		bitscrambler_free(sender);
		sender = NULL;
	}
	if (receiver != NULL) {
		bitscrambler_ll_select_peripheral(BITSCRAMBLER_LL_GET_HW(0),
										  BITSCRAMBLER_DIR_RX,
										  SOC_BITSCRAMBLER_ATTACH_NONE);
		bitscrambler_free(receiver);
		receiver = NULL;
	}
	if (finished != NULL) {
		vSemaphoreDelete(finished);
		finished = NULL;
	}
}
