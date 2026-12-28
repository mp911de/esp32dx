#include "radio.h"

#include <stdatomic.h>

#include "bluetooth.h"
#include "eh_common_caps.h"
#include "eh_host_mcu_transport_init_event.h"
#include "esp_hosted.h"

esp_err_t radio_start(void) {
	return esp_hosted_init() == 0 && esp_hosted_connect_to_slave() == 0
			   ? ESP_OK
			   : ESP_FAIL;
}

void radio_wifi_settled(void) {
	static atomic_bool bluetooth_running;
	if (!atomic_exchange(&bluetooth_running, true)) {
		bluetooth_run();
	}
}

const char* radio_chip(void) {
	switch (eh_host_mcu_transport_get_chip_id()) {
		case EH_PRIV_FIRMWARE_CHIP_ESP32:
			return "ESP32";
		case EH_PRIV_FIRMWARE_CHIP_ESP32S3:
			return "ESP32-S3";
		case EH_PRIV_FIRMWARE_CHIP_UNRECOGNIZED:
			return "";
		default:
			return "unknown";
	}
}
