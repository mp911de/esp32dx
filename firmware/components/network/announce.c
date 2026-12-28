#include "announce.h"

#include <stdatomic.h>

#include "esp_log.h"
#include "mdns.h"

enum { TEXT_MAX = 8 };

static const char* const TAG = "announce";
static const char* const SERVICE = "_esp386dx";
static const char* const PROTOCOL = "_tcp";

static atomic_bool announced;

void network_announce(const char* host, uint16_t port, const AnnounceText* text,
					  size_t count) {
	mdns_txt_item_t items[TEXT_MAX];
	esp_err_t result = count <= TEXT_MAX ? mdns_init() : ESP_ERR_INVALID_SIZE;
	for (size_t index = 0; result == ESP_OK && index < count; index++) {
		items[index] = (mdns_txt_item_t){text[index].key, text[index].value};
	}
	if (result == ESP_OK) {
		result = mdns_hostname_set(host);
	}
	if (result == ESP_OK) {
		result = mdns_service_add(NULL, SERVICE, PROTOCOL, port, items, count);
	}
	atomic_store(&announced, result == ESP_OK);
	if (result != ESP_OK) {
		ESP_LOGW(TAG, "The Device is not announced: %s",
				 esp_err_to_name(result));
	}
}

void network_announce_text(const char* key, const char* value) {
	if (atomic_load(&announced)) {
		(void)mdns_service_txt_item_set(SERVICE, PROTOCOL, key, value);
	}
}
