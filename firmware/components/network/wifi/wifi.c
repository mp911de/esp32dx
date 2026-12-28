#include "wifi.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "announce.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_hosted_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "network-time.h"
#include "nvs-store.h"
#include "priority.h"
#include "radio.h"
#include "setup-dns.h"

enum {
	PASSWORD_MIN = 8,
	SETUP_CHANNEL = 6,
	SETUP_CLIENTS = 2,
	SCAN = 16,
	TASK_STACK = 4096,
	DO_SCAN = 1U << 0,
	DO_JOIN = 1U << 1,
	DO_FORGET = 1U << 2,
	DO_RECONNECT = 1U << 3,
	DO_JOINED = 1U << 4,
	DO_RETRY = 1U << 5,
	DO_ASSOCIATED = 1U << 6,
	RETRY_MS = 5000,
	LINK_MS = 5000,
	RETRY_MAX_MS = 60000,
	SETUP_GRACE_MS = 60000,
	SETUP_CLOSE_MS = 15000,
};

static const char* const TAG = "wifi";
static const char* const SETUP_NETWORK = "esp386dx-setup";
static const char* const SILENT = "Radio timeout";
static const char* const LOST = "Radio offline";
static const char* const STORE = "wifi";
static const char* const STATION = "station";

static _Atomic WifiState state = WIFI_ABSENT;
static atomic_uchar disconnect_reason;
static atomic_bool start_requested;
static atomic_bool broken;
static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static esp_netif_t* setup_netif;
static esp_netif_t* station_netif;
static char address[16];
static char network[WIFI_SSID];
static char passphrase[WIFI_PASSWORD];
static char requested[WIFI_SSID];
static WifiNetwork networks_seen[SCAN];
static size_t networks_count;
static char portal[32];
static _Atomic uint32_t portal_address;
static atomic_bool setup_open;
static bool setup_pending;
static TickType_t setup_due;
static bool retry_pending;
static TickType_t retry_due;
static uint32_t retry_ms = RETRY_MS;
static bool scan_pending;
static atomic_bool associated;
static atomic_bool leaving;
static atomic_int setup_clients;
static WifiStatus link_seen;
static TickType_t link_due;

static const char* refused_because(uint8_t reason) {
	if (reason == WIFI_REASON_AUTH_FAIL ||
		reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
		reason == WIFI_REASON_HANDSHAKE_TIMEOUT) {
		return "Authentication failed";
	}
	if (reason == WIFI_REASON_NO_AP_FOUND) {
		return "Network not found";
	}
	return "Connection failed";
}

static void notify(uint32_t work) {
	if (worker != NULL) {
		(void)xTaskNotify(worker, work, eSetBits);
	}
}

static void silenced(void) {
	atomic_store(&disconnect_reason, 0);
	atomic_store(&state, WIFI_FAILED);
}

static void changed(void* context, esp_event_base_t base, int32_t id,
					void* data) {
	(void)context;
	if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
		const WifiState now = atomic_load(&state);
		const wifi_event_sta_disconnected_t* lost = data;
		ESP_LOGW(TAG, "Disconnect reason %u", (unsigned)lost->reason);
		if (atomic_exchange(&leaving, false) &&
			lost->reason == WIFI_REASON_ASSOC_LEAVE) {
			return;
		}
		if (now == WIFI_JOINED) {
			atomic_store(&state, WIFI_JOINING);
			notify(DO_RECONNECT);
		} else if (now == WIFI_JOINING) {
			atomic_store(&disconnect_reason, lost->reason);
			atomic_store(&state, WIFI_FAILED);
			notify(DO_RETRY);
		}
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
		atomic_store(&leaving, false);
		atomic_store(&associated, true);
		notify(DO_ASSOCIATED);
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
		const WifiState now = atomic_load(&state);
		if (now == WIFI_JOINED || now == WIFI_JOINING) {
			ESP_LOGW(TAG, "The Radio module stopped the station");
			silenced();
			notify(DO_RETRY);
		}
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
		atomic_fetch_add(&setup_clients, 1);
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
		if (atomic_load(&setup_clients) > 0) {
			atomic_fetch_sub(&setup_clients, 1);
		}
	} else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
		const ip_event_got_ip_t* got = data;
		xSemaphoreTake(lock, portMAX_DELAY);
		(void)snprintf(address, sizeof(address), IPSTR,
					   IP2STR(&got->ip_info.ip));
		xSemaphoreGive(lock);
		atomic_store(&state, WIFI_JOINED);
		notify(DO_JOINED);
		network_time_connected();
	} else if (base == ESP_HOSTED_EVENT &&
			   (id == ESP_HOSTED_EVENT_TRANSPORT_FAILURE ||
				id == ESP_HOSTED_EVENT_TRANSPORT_DOWN)) {
		const bool first = !atomic_exchange(&broken, true);
		silenced();
		xSemaphoreTake(lock, portMAX_DELAY);
		networks_count = 0;
		xSemaphoreGive(lock);
		if (first) {
			esp_netif_action_stop(station_netif, base, id, data);
			esp_netif_action_stop(setup_netif, base, id, data);
		}
	}
}

static esp_err_t start(void) {
	setup_netif = esp_netif_create_default_wifi_ap();
	station_netif = esp_netif_create_default_wifi_sta();
	const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
	esp_err_t result = radio_start();
	if (result == ESP_OK) {
		result = esp_wifi_init(&init);
	}
	if (result == ESP_OK) {
		result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
	}
	if (result == ESP_OK) {
		result = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
											changed, NULL);
	}
	if (result == ESP_OK) {
		result = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
											changed, NULL);
	}
	if (result == ESP_OK) {
		result = esp_event_handler_register(ESP_HOSTED_EVENT, ESP_EVENT_ANY_ID,
											changed, NULL);
	}
	if (result == ESP_OK) {
		result = esp_wifi_set_mode(WIFI_MODE_STA);
	}
	return result == ESP_OK ? esp_wifi_start() : result;
}

static void setup_again(void) {
	setup_pending = !atomic_load(&broken);
	setup_due = xTaskGetTickCount() + pdMS_TO_TICKS(RETRY_MS);
}

static void open_setup(void) {
	setup_pending = false;
	if (atomic_load(&setup_open)) {
		return;
	}
	wifi_config_t setup = {.ap = {.channel = SETUP_CHANNEL,
								  .max_connection = SETUP_CLIENTS,
								  .authmode = WIFI_AUTH_OPEN}};
	setup.ap.ssid_len = (uint8_t)strlen(SETUP_NETWORK);
	memcpy(setup.ap.ssid, SETUP_NETWORK, setup.ap.ssid_len);
	esp_err_t result = esp_wifi_set_mode(WIFI_MODE_APSTA);
	if (result == ESP_OK) {
		result = esp_wifi_set_config(WIFI_IF_AP, &setup);
	}
	if (result != ESP_OK) {
		ESP_LOGW(TAG, "The setup network %s did not open: %s", SETUP_NETWORK,
				 esp_err_to_name(result));
		(void)esp_wifi_set_mode(WIFI_MODE_STA);
		setup_again();
		return;
	}
	atomic_store(&setup_open, true);
	ESP_LOGI(TAG, "Setup network %s open", SETUP_NETWORK);
}

static void close_setup(void) {
	setup_pending = false;
	if (!atomic_load(&setup_open)) {
		return;
	}
	if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) {
		setup_again();
	} else {
		atomic_store(&setup_open, false);
		atomic_store(&setup_clients, 0);
		ESP_LOGI(TAG, "Setup network %s closed", SETUP_NETWORK);
	}
}

static void open_setup_later(void) {
	if (atomic_load(&setup_open)) {
		setup_pending = false;
	} else if (!setup_pending) {
		setup_pending = true;
		setup_due = xTaskGetTickCount() + pdMS_TO_TICKS(SETUP_GRACE_MS);
	}
}

static void retry_later(void) {
	retry_pending = true;
	retry_due = xTaskGetTickCount() +
				pdMS_TO_TICKS(atomic_load(&setup_clients) > 0 ? RETRY_MAX_MS
															  : retry_ms);
	retry_ms = retry_ms < RETRY_MAX_MS / 2 ? retry_ms * 2 : RETRY_MAX_MS;
}

static void joined(void) {
	retry_ms = RETRY_MS;
	retry_pending = false;
	setup_pending = atomic_load(&setup_open);
	if (setup_pending) {
		setup_due = xTaskGetTickCount() + pdMS_TO_TICKS(SETUP_CLOSE_MS);
	}
}

static bool due(bool pending, TickType_t when) {
	return pending && (int32_t)(when - xTaskGetTickCount()) <= 0;
}

static TickType_t sooner(TickType_t wait, bool pending, TickType_t when) {
	if (!pending) {
		return wait;
	}
	const int32_t left = (int32_t)(when - xTaskGetTickCount());
	const TickType_t own = left > 0 ? (TickType_t)left : 0;
	return own < wait ? own : wait;
}

static TickType_t until_due(void) {
	const TickType_t wait = sooner(portMAX_DELAY, setup_pending, setup_due);
	return sooner(sooner(wait, retry_pending, retry_due),
				  atomic_load(&state) == WIFI_JOINED && !atomic_load(&broken),
				  link_due);
}

typedef struct {
	uint8_t ssid[sizeof(((wifi_sta_config_t*)0)->ssid)];
	uint8_t password[sizeof(((wifi_sta_config_t*)0)->password)];
} Station;

static void station_load(wifi_config_t* config) {
	Station station;
	size_t length = sizeof(station);
	if (nvs_store_get(STORE, STATION, &station, &length) == ESP_OK &&
		length == sizeof(station)) {
		memcpy(config->sta.ssid, station.ssid, sizeof(station.ssid));
		memcpy(config->sta.password, station.password,
			   sizeof(station.password));
	}
	memset(&station, 0, sizeof(station));
}

static void station_save(const wifi_config_t* config) {
	Station station;
	memcpy(station.ssid, config->sta.ssid, sizeof(station.ssid));
	memcpy(station.password, config->sta.password, sizeof(station.password));
	const esp_err_t result =
		nvs_store_set(STORE, STATION, &station, sizeof(station));
	memset(&station, 0, sizeof(station));
	if (result != ESP_OK) {
		ESP_LOGW(TAG, "The network is not remembered: %s",
				 esp_err_to_name(result));
	}
}

static void station_erase(void) { (void)nvs_store_erase(STORE, STATION); }

static void connect_remembered(void) {
	retry_pending = false;
	wifi_config_t config = {0};
	station_load(&config);
	const bool remembered = config.sta.ssid[0] != '\0';
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)snprintf(network, sizeof(network), "%s",
				   remembered ? (const char*)config.sta.ssid : "");
	xSemaphoreGive(lock);
	if (!remembered) {
		atomic_store(&state, WIFI_SETUP);
		open_setup();
		return;
	}
	atomic_store(&state, WIFI_JOINING);
	open_setup_later();
	if (esp_wifi_set_config(WIFI_IF_STA, &config) != ESP_OK ||
		esp_wifi_connect() != ESP_OK) {
		silenced();
		retry_later();
	}
}

static int by_name(const void* left, const void* right) {
	return strcmp(((const WifiNetwork*)left)->ssid,
				  ((const WifiNetwork*)right)->ssid);
}

static void scan(void) {
	EXT_RAM_BSS_ATTR static wifi_ap_record_t found[SCAN];
	uint16_t count = SCAN;
	if (esp_wifi_scan_start(NULL, true) != ESP_OK ||
		esp_wifi_scan_get_ap_records(&count, found) != ESP_OK) {
		ESP_LOGW(TAG, "The Wi-Fi search on the Radio module failed");
		count = 0;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	uint16_t kept = 0;
	for (uint16_t index = 0; index < count; index++) {
		const char* ssid = (const char*)found[index].ssid;
		uint16_t at = 0;
		while (at < kept && strcmp(networks_seen[at].ssid, ssid) != 0) {
			at++;
		}
		const int signal = (int)found[index].rssi;
		if (at < kept) {
			if (signal > networks_seen[at].signal) {
				networks_seen[at].signal = signal;
			}
			continue;
		}
		(void)snprintf(networks_seen[kept].ssid,
					   sizeof(networks_seen[kept].ssid), "%s", ssid);
		networks_seen[kept].signal = signal;
		networks_seen[kept].secured = found[index].authmode != WIFI_AUTH_OPEN;
		kept++;
	}
	qsort(networks_seen, kept, sizeof(networks_seen[0]), by_name);
	networks_count = kept;
	xSemaphoreGive(lock);
}

static void leave(void) {
	atomic_store(&leaving, true);
	(void)esp_wifi_disconnect();
}

static void describe_link(void) {
	WifiStatus seen = {0};
	wifi_ap_record_t access = {0};
	esp_netif_ip_info_t route = {0};
	uint8_t mac[6] = {0};
	if (esp_wifi_sta_get_ap_info(&access) == ESP_OK) {
		seen.signal = (int)access.rssi;
		seen.channel = access.primary;
	}
	if (esp_netif_get_ip_info(station_netif, &route) == ESP_OK) {
		(void)snprintf(seen.gateway, sizeof(seen.gateway), IPSTR,
					   IP2STR(&route.gw));
	}
	const bool named = esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK;
	xSemaphoreTake(lock, portMAX_DELAY);
	if (named) {
		(void)snprintf(seen.mac, sizeof(seen.mac), MACSTR, MAC2STR(mac));
	} else {
		memcpy(seen.mac, link_seen.mac, sizeof(seen.mac));
	}
	link_seen = seen;
	xSemaphoreGive(lock);
	link_due = xTaskGetTickCount() + pdMS_TO_TICKS(LINK_MS);
}

static void join(void) {
	retry_ms = RETRY_MS;
	retry_pending = false;
	wifi_config_t config = {0};
	xSemaphoreTake(lock, portMAX_DELAY);
	memcpy(config.sta.ssid, requested,
		   strnlen(requested, sizeof(config.sta.ssid)));
	memcpy(config.sta.password, passphrase,
		   strnlen(passphrase, sizeof(config.sta.password)));
	memset(passphrase, 0, sizeof(passphrase));
	xSemaphoreGive(lock);
	leave();
	if (esp_wifi_set_config(WIFI_IF_STA, &config) != ESP_OK) {
		silenced();
		retry_later();
		return;
	}
	station_save(&config);
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)snprintf(network, sizeof(network), "%s", requested);
	xSemaphoreGive(lock);
	atomic_store(&state, WIFI_JOINING);
	open_setup_later();
	if (esp_wifi_connect() != ESP_OK) {
		silenced();
		retry_later();
	}
}

static void forget(void) {
	retry_pending = false;
	leave();
	station_erase();
	wifi_config_t none = {0};
	if (esp_wifi_set_config(WIFI_IF_STA, &none) != ESP_OK) {
		silenced();
		retry_later();
		return;
	}
	atomic_store(&state, WIFI_SETUP);
	open_setup();
}

static void open_portal(void) {
	esp_netif_ip_info_t setup = {0};
	if (esp_netif_get_ip_info(setup_netif, &setup) != ESP_OK) {
		ESP_LOGW(TAG, "The setup network has no address, so no portal");
		return;
	}
	(void)snprintf(portal, sizeof(portal), "http://" IPSTR "/",
				   IP2STR(&setup.ip));
	atomic_store(&portal_address, setup.ip.addr);
	setup_dns_start(setup.ip.addr, setup.netmask.addr);
}

static void work(void* unused) {
	(void)unused;
	const esp_err_t result = start();
	if (result != ESP_OK) {
		ESP_LOGW(TAG, "Wi-Fi on the Radio module did not start: %s",
				 esp_err_to_name(result));
		silenced();
		worker = NULL;
		radio_wifi_settled();
		vTaskDelete(NULL);
		return;
	}
	network_announce_text("radio", radio_chip());
	open_portal();
	describe_link();
	connect_remembered();
	scan_pending = true;
	for (;;) {
		if (atomic_load(&state) != WIFI_JOINING || atomic_load(&associated)) {
			radio_wifi_settled();
		}
		if (scan_pending &&
			(atomic_load(&state) != WIFI_JOINING || atomic_load(&setup_open))) {
			scan_pending = false;
			scan();
		}
		uint32_t work_mask = 0;
		(void)xTaskNotifyWait(0, UINT32_MAX, &work_mask, until_due());
		if ((work_mask & DO_JOINED) != 0) {
			joined();
			link_due = xTaskGetTickCount();
		}
		if ((work_mask & DO_FORGET) != 0) {
			forget();
		}
		if ((work_mask & DO_JOIN) != 0) {
			join();
		}
		if ((work_mask & DO_RECONNECT) != 0) {
			connect_remembered();
		}
		if ((work_mask & DO_SCAN) != 0) {
			scan_pending = true;
		}
		if ((work_mask & DO_RETRY) != 0 && atomic_load(&state) == WIFI_FAILED) {
			retry_later();
		}
		if (due(retry_pending, retry_due)) {
			retry_pending = false;
			if (!atomic_load(&broken) && atomic_load(&state) == WIFI_FAILED) {
				connect_remembered();
			}
		}
		if (due(atomic_load(&state) == WIFI_JOINED && !atomic_load(&broken),
				link_due)) {
			describe_link();
		}
		if (due(setup_pending, setup_due)) {
			if (atomic_load(&state) == WIFI_JOINED) {
				close_setup();
			} else {
				open_setup();
			}
		}
	}
}

static bool running(void) {
	return atomic_load(&state) != WIFI_ABSENT && worker != NULL;
}

void wifi_start(void) {
	if (!atomic_exchange(&start_requested, true)) {
		lock = xSemaphoreCreateMutexStatic(&lock_memory);
		if (xTaskCreatePinnedToCore(work, "wifi", TASK_STACK, NULL,
									PRIORITY_WIFI, &worker,
									CORE_DEVICES) != pdPASS) {
			worker = NULL;
		}
	}
}

bool wifi_setup_redirect_url(int socket, char* url, size_t capacity) {
	const uint32_t own = atomic_load(&portal_address);
	struct sockaddr_storage local = {0};
	socklen_t length = sizeof(local);
	if (own == 0 || !atomic_load(&setup_open) ||
		getsockname(socket, (struct sockaddr*)&local, &length) != 0) {
		return false;
	}
	uint32_t reached = 0;
	if (local.ss_family == AF_INET) {
		reached = ((const struct sockaddr_in*)&local)->sin_addr.s_addr;
	} else if (local.ss_family == AF_INET6) {
		memcpy(&reached,
			   &((const struct sockaddr_in6*)&local)->sin6_addr.s6_addr[12],
			   sizeof(reached));
	}
	if (reached != own) {
		return false;
	}
	(void)snprintf(url, capacity, "%s", portal);
	return true;
}

void wifi_status(WifiStatus* status) {
	const WifiState now = atomic_load(&state);
	status->state = now;
	(void)snprintf(status->setup_network, sizeof(status->setup_network), "%s",
				   SETUP_NETWORK);
	status->setup_open = atomic_load(&setup_open);
	if (now == WIFI_ABSENT) {
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	if (now != WIFI_SETUP) {
		(void)snprintf(status->ssid, sizeof(status->ssid), "%s", network);
	}
	if (now == WIFI_JOINED) {
		(void)snprintf(status->address, sizeof(status->address), "%s", address);
	}
	memcpy(status->mac, link_seen.mac, sizeof(status->mac));
	if (now == WIFI_JOINED) {
		status->signal = link_seen.signal;
		status->channel = link_seen.channel;
		memcpy(status->gateway, link_seen.gateway, sizeof(status->gateway));
	}
	xSemaphoreGive(lock);
	if (now == WIFI_FAILED) {
		status->disconnect_reason = atomic_load(&disconnect_reason);
		status->error = status->disconnect_reason
							? refused_because(status->disconnect_reason)
							: (atomic_load(&broken) ? LOST : SILENT);
	}
}

size_t wifi_scan(WifiNetwork* networks, size_t capacity) {
	if (!running()) {
		return 0;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const size_t count = networks_count < capacity ? networks_count : capacity;
	memcpy(networks, networks_seen, count * sizeof(WifiNetwork));
	xSemaphoreGive(lock);
	notify(DO_SCAN);
	return count;
}

bool wifi_join(const char* ssid, const char* password) {
	const size_t length = strlen(password);
	if (!running() || atomic_load(&broken) ||
		(length > 0 && length < PASSWORD_MIN) || length >= sizeof(passphrase)) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)snprintf(requested, sizeof(requested), "%s", ssid);
	(void)snprintf(passphrase, sizeof(passphrase), "%s", password);
	xSemaphoreGive(lock);
	notify(DO_JOIN);
	return true;
}

void wifi_forget(void) {
	if (!running()) {
		return;
	}
	notify(DO_FORGET);
}
