#include "wifi.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bluetooth.h"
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
#include "priority.h"
#include "radio.h"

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
	DO_BLUETOOTH = 1U << 6,
	RETRY_MS = 5000,
	LINK_MS = 5000,
	RETRY_MAX_MS = 60000,
	SETUP_GRACE_MS = 60000,
	SETUP_CLOSE_MS = 15000,
	NAMES_PORT = 53,
	NAMES_STACK = 3072,
	NAMES_PACKET = 512,
	NAMES_HEADER = 12,
	NAMES_ANSWER = 16,
	NAMES_TTL_S = 60,
	TYPE_A = 1,
};

static const char* const TAG = "wifi";
static const char* const SETUP_NETWORK = "esp386dx-setup";
static const char* const SILENT = "Radio timeout";
static const char* const LOST = "Radio offline";

static _Atomic WifiState state = WIFI_ABSENT;
static atomic_uchar disconnect_reason;
static atomic_bool asked;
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
static uint32_t setup_mask;
static atomic_bool setup_open;
static bool setup_pending;
static TickType_t setup_due;
static bool retry_pending;
static TickType_t retry_due;
static uint32_t retry_ms = RETRY_MS;
static bool scan_pending;
static bool bluetooth_pending = true;
static atomic_bool logged_in;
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

static void ask(uint32_t work) {
	if (worker != NULL) {
		(void)xTaskNotify(worker, work, eSetBits);
	}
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
			ask(DO_RECONNECT);
		} else if (now == WIFI_JOINING) {
			atomic_store(&disconnect_reason, lost->reason);
			atomic_store(&state, WIFI_FAILED);
			ask(DO_RETRY);
		}
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
		atomic_store(&leaving, false);
		atomic_store(&logged_in, true);
		ask(DO_BLUETOOTH);
	} else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) {
		const WifiState now = atomic_load(&state);
		if (now == WIFI_JOINED || now == WIFI_JOINING) {
			ESP_LOGW(TAG, "The Radio module stopped the station");
			atomic_store(&disconnect_reason, 0);
			atomic_store(&state, WIFI_FAILED);
			ask(DO_RETRY);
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
		ask(DO_JOINED);
		network_time_connected();
	} else if (base == ESP_HOSTED_EVENT &&
			   (id == ESP_HOSTED_EVENT_TRANSPORT_FAILURE ||
				id == ESP_HOSTED_EVENT_TRANSPORT_DOWN)) {
		const bool first = !atomic_exchange(&broken, true);
		atomic_store(&disconnect_reason, 0);
		atomic_store(&state, WIFI_FAILED);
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

static void silenced(void) {
	atomic_store(&disconnect_reason, 0);
	atomic_store(&state, WIFI_FAILED);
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

static void reconnect(void) {
	retry_pending = false;
	wifi_config_t joined = {0};
	if (esp_wifi_get_config(WIFI_IF_STA, &joined) != ESP_OK) {
		silenced();
		retry_later();
		return;
	}
	const bool remembered = joined.sta.ssid[0] != '\0';
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)snprintf(network, sizeof(network), "%s",
				   remembered ? (const char*)joined.sta.ssid : "");
	xSemaphoreGive(lock);
	if (!remembered) {
		atomic_store(&state, WIFI_SETUP);
		open_setup();
		return;
	}
	atomic_store(&state, WIFI_JOINING);
	open_setup_later();
	if (esp_wifi_connect() != ESP_OK) {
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
	wifi_config_t joined = {0};
	xSemaphoreTake(lock, portMAX_DELAY);
	memcpy(joined.sta.ssid, requested,
		   strnlen(requested, sizeof(joined.sta.ssid)));
	memcpy(joined.sta.password, passphrase,
		   strnlen(passphrase, sizeof(joined.sta.password)));
	memset(passphrase, 0, sizeof(passphrase));
	xSemaphoreGive(lock);
	leave();
	if (esp_wifi_set_config(WIFI_IF_STA, &joined) != ESP_OK) {
		silenced();
		retry_later();
		return;
	}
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
	wifi_config_t none = {0};
	if (esp_wifi_set_config(WIFI_IF_STA, &none) != ESP_OK) {
		silenced();
		retry_later();
		return;
	}
	atomic_store(&state, WIFI_SETUP);
	open_setup();
}

static size_t question_end(const uint8_t* packet, int length) {
	if (length < NAMES_HEADER || (packet[2] & 0xf8U) != 0 || packet[4] != 0 ||
		packet[5] != 1) {
		return 0;
	}
	size_t at = NAMES_HEADER;
	while (at < (size_t)length && packet[at] != 0) {
		if ((packet[at] & 0xc0U) != 0) {
			return 0;
		}
		at += (size_t)packet[at] + 1U;
	}
	return at + 5U <= (size_t)length ? at + 5U : 0;
}

static size_t answer(uint8_t* packet, size_t end, uint32_t target) {
	const bool asks_address =
		packet[end - 4U] == 0 && packet[end - 3U] == TYPE_A;
	packet[2] = (uint8_t)(0x84U | (packet[2] & 0x01U));
	packet[3] = 0x80;
	packet[6] = 0;
	packet[7] = asks_address ? 1 : 0;
	memset(&packet[8], 0, 4);
	if (!asks_address) {
		return end;
	}
	const uint8_t record[NAMES_ANSWER - 4] = {
		0xc0, NAMES_HEADER, 0, TYPE_A, 0, 1, 0, 0, 0, NAMES_TTL_S, 0, 4};
	memcpy(&packet[end], record, sizeof(record));
	memcpy(&packet[end + sizeof(record)], &target, sizeof(target));
	return end + NAMES_ANSWER;
}

static void answer_names(void* unused) {
	(void)unused;
	const uint32_t own = atomic_load(&portal_address);
	struct sockaddr_in bound = {.sin_family = AF_INET,
								.sin_port = htons(NAMES_PORT),
								.sin_addr.s_addr = htonl(INADDR_ANY)};
	const int names = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (names < 0 ||
		bind(names, (struct sockaddr*)&bound, sizeof(bound)) != 0) {
		ESP_LOGW(TAG, "The setup network answers no names: %d", errno);
		if (names >= 0) {
			(void)close(names);
		}
		vTaskDelete(NULL);
		return;
	}
	static uint8_t packet[NAMES_PACKET];
	for (;;) {
		struct sockaddr_in from = {0};
		socklen_t from_length = sizeof(from);
		const int length =
			recvfrom(names, packet, sizeof(packet) - NAMES_ANSWER, 0,
					 (struct sockaddr*)&from, &from_length);
		const bool setup_client =
			(from.sin_addr.s_addr & setup_mask) == (own & setup_mask);
		const size_t end = setup_client ? question_end(packet, length) : 0;
		if (end != 0) {
			(void)sendto(names, packet, answer(packet, end, own), 0,
						 (struct sockaddr*)&from, from_length);
		}
	}
}

static void open_portal(void) {
	esp_netif_ip_info_t setup = {0};
	if (esp_netif_get_ip_info(setup_netif, &setup) != ESP_OK) {
		ESP_LOGW(TAG, "The setup network has no address, so no portal");
		return;
	}
	(void)snprintf(portal, sizeof(portal), "http://" IPSTR "/",
				   IP2STR(&setup.ip));
	setup_mask = setup.netmask.addr;
	atomic_store(&portal_address, setup.ip.addr);
	if (xTaskCreatePinnedToCore(answer_names, "setup names", NAMES_STACK, NULL,
								PRIORITY_WIFI, NULL, CORE_DEVICES) != pdPASS) {
		ESP_LOGW(TAG, "The setup network answers no names: no task");
	}
}

static void work(void* unused) {
	(void)unused;
	const esp_err_t result = start();
	if (result != ESP_OK) {
		ESP_LOGW(TAG, "Wi-Fi on the Radio module did not start: %s",
				 esp_err_to_name(result));
		silenced();
		worker = NULL;
		bluetooth_run();
		vTaskDelete(NULL);
		return;
	}
	open_portal();
	describe_link();
	reconnect();
	scan_pending = true;
	for (;;) {
		if (bluetooth_pending &&
			(atomic_load(&state) != WIFI_JOINING || atomic_load(&logged_in))) {
			bluetooth_pending = false;
			bluetooth_run();
		}
		if (scan_pending &&
			(atomic_load(&state) != WIFI_JOINING || atomic_load(&setup_open))) {
			scan_pending = false;
			scan();
		}
		uint32_t asked_for = 0;
		(void)xTaskNotifyWait(0, UINT32_MAX, &asked_for, until_due());
		if ((asked_for & DO_JOINED) != 0) {
			joined();
			link_due = xTaskGetTickCount();
		}
		if ((asked_for & DO_FORGET) != 0) {
			forget();
		}
		if ((asked_for & DO_JOIN) != 0) {
			join();
		}
		if ((asked_for & DO_RECONNECT) != 0) {
			reconnect();
		}
		if ((asked_for & DO_SCAN) != 0) {
			scan_pending = true;
		}
		if ((asked_for & DO_RETRY) != 0 && atomic_load(&state) == WIFI_FAILED) {
			retry_later();
		}
		if (due(retry_pending, retry_due)) {
			retry_pending = false;
			if (!atomic_load(&broken) && atomic_load(&state) == WIFI_FAILED) {
				reconnect();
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

static bool started(void) {
	return atomic_load(&state) != WIFI_ABSENT && worker != NULL;
}

void wifi_start(void) {
	if (!atomic_exchange(&asked, true)) {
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
	if (!started()) {
		return 0;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const size_t count = networks_count < capacity ? networks_count : capacity;
	memcpy(networks, networks_seen, count * sizeof(WifiNetwork));
	xSemaphoreGive(lock);
	ask(DO_SCAN);
	return count;
}

bool wifi_join(const char* ssid, const char* password) {
	const size_t length = strlen(password);
	if (!started() || atomic_load(&broken) ||
		(length > 0 && length < PASSWORD_MIN) || length >= sizeof(passphrase)) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)snprintf(requested, sizeof(requested), "%s", ssid);
	(void)snprintf(passphrase, sizeof(passphrase), "%s", password);
	xSemaphoreGive(lock);
	ask(DO_JOIN);
	return true;
}

void wifi_forget(void) {
	if (!started()) {
		return;
	}
	ask(DO_FORGET);
}
