#include "esp_app_desc.h"
#include "esp_log.h"

void app_main(void) {
	ESP_LOGI("esp386dx", "esp386dx %s (%s)", esp_app_get_description()->version,
			 ESP386_VARIANT);
}
