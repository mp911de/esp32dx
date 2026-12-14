#include "network-time.h"

#include <stdatomic.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"

static _Atomic uint32_t last_sync;

uint32_t network_time_last_sync(void) { return atomic_load(&last_sync); }

static void synchronized_time(void* context, esp_event_base_t base, int32_t id,
							  void* data) {
	(void)context;
	(void)base;
	(void)id;
	const esp_netif_sntp_time_sync_t* event = data;
	atomic_store(&last_sync, event->tv.tv_sec);
}

void network_time_connected(void) {
	static bool initialized;
	esp_err_t result = ESP_OK;
	if (initialized) {
		result = esp_netif_sntp_start();
	} else {
		esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
			3, ESP_SNTP_SERVER_LIST("time.cloudflare.com", "pool.ntp.org",
									"de.pool.ntp.org"));
		config.wait_for_sync = false;
		result = esp_event_handler_register(
			NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, synchronized_time, NULL);
		if (result == ESP_OK) {
			result = esp_netif_sntp_init(&config);
			initialized = result == ESP_OK;
			if (!initialized) {
				esp_event_handler_unregister(
					NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, synchronized_time);
			}
		}
	}
	if (result != ESP_OK) {
		ESP_LOGW("SNTP", "Start failed: %s", esp_err_to_name(result));
	}
}
