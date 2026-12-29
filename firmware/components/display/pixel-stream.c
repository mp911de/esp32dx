#include "pixel-stream.h"

#include "driver/bitscrambler.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_private/gdma.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hal/bitscrambler_ll.h"
#include "hal/bitscrambler_peri_select.h"
#include "hal/gdma_channel.h"

enum { BURST = 32, TIMEOUT_MS = 200 };

static const char* const tag = "display";
static bitscrambler_handle_t sender;
static bitscrambler_handle_t receiver;
static gdma_channel_handle_t read_channel;
static gdma_channel_handle_t write_channel;
static SemaphoreHandle_t finished;

static bool IRAM_ATTR received(gdma_channel_handle_t channel,
							   gdma_event_data_t* event, void* context) {
	(void)channel;
	(void)event;
	(void)context;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(finished, &wake);
	return wake == pdTRUE;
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

static esp_err_t open_scrambler(const void* program) {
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
	ESP_RETURN_ON_ERROR(bitscrambler_load_program(sender, program), tag,
						"program");
	bitscrambler_ll_enable_loopback(BITSCRAMBLER_LL_GET_HW(0), true);
	return ESP_OK;
}

esp_err_t pixel_stream_open(const void* program) {
	finished = xSemaphoreCreateBinary();
	if (finished == NULL) {
		return ESP_ERR_NO_MEM;
	}
	ESP_RETURN_ON_ERROR(open_channels(), tag, "channels");
	return open_scrambler(program);
}

static void stop(void) {
	(void)gdma_stop(write_channel);
	(void)gdma_stop(read_channel);
	(void)gdma_reset(write_channel);
	(void)gdma_reset(read_channel);
}

esp_err_t pixel_stream_run(PixelItem* reads, PixelItem* writes,
						   const PixelItem* last_write) {
	stop();
	ESP_RETURN_ON_ERROR(bitscrambler_reset(sender), tag, "reset");
	(void)xSemaphoreTake(finished, 0);
	ESP_RETURN_ON_ERROR(gdma_start(write_channel, (intptr_t)writes), tag,
						"start write");
	ESP_RETURN_ON_ERROR(gdma_start(read_channel, (intptr_t)reads), tag,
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

void pixel_stream_close(void) {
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
