#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"

enum { PERIOD_MS = 1000 };

static atomic_uint pulled;

bool service_translation_ready(void) {
	return service_config->translation != NULL &&
		   (TickType_t)(xTaskGetTickCount() - atomic_load(&pulled)) >=
			   pdMS_TO_TICKS(PERIOD_MS);
}

void service_translation_flush(void) {
	if (service_translation_ready()) {
		atomic_store(&pulled, xTaskGetTickCount());
		(void)service_config->translation->pull();
	}
}

static esp_err_t report(httpd_req_t* request) {
	const char* json = service_config->translation->json();
	return json != NULL
			   ? service_reply_json(request, json)
			   : httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
									 "BART statistics too large.");
}

static esp_err_t restart(httpd_req_t* request) {
	if (!service_config->translation->clear()) {
		return httpd_resp_send_custom_err(
			request, "409 Conflict",
			"The Guest is not running. The statistics clear when it runs.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

esp_err_t service_translation_register(void) {
	if (service_config->translation == NULL) {
		return ESP_OK;
	}
	(void)service_panel_add("bart", "BART", service_config->translation->panel);
	static const ServiceRoute routes[] = {
		{"/api/v1/bart", HTTP_GET, report},
		{"/api/v1/bart", HTTP_DELETE, restart},
	};
	return service_register_routes(routes, sizeof(routes) / sizeof(routes[0]));
}
