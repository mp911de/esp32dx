#include "radio.h"

#include "esp_hosted.h"

esp_err_t radio_start(void) {
	return esp_hosted_init() == 0 && esp_hosted_connect_to_slave() == 0
			   ? ESP_OK
			   : ESP_FAIL;
}
