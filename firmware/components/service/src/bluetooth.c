#include "bluetooth.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "internal.h"

enum { ESCAPED = PAIRING_NAME * 6 };

static const char* const PROMPTS[] = {"none", "passkey", "pin", "compare"};

static const char* const ADDRESS_NEEDED =
	"Name the device with address=AA:BB:CC:DD:EE:FF.";

static size_t append_devices(char* json, size_t capacity, size_t used,
							 const char* key, const PairingDevice* devices,
							 size_t count, bool found) {
	used = service_json_append(json, capacity, used, ",\"%s\":[", key);
	for (size_t index = 0; index < count; index++) {
		const PairingDevice* device = &devices[index];
		char address[PAIRING_ADDRESS_TEXT];
		char name[ESCAPED];
		pairing_address_text(device->address, address);
		service_json_escape(name, sizeof(name), device->name);
		used = service_json_append(
			json, capacity, used,
			"%s{\"address\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\",",
			index > 0 ? "," : "", address, name,
			pairing_kind_name(device->kind));
		used = found
				   ? service_json_append(json, capacity, used, "\"signal\":%d}",
										 device->signal)
				   : service_json_append(json, capacity, used,
										 "\"connected\":%s,\"unreadable\":%s}",
										 device->connected ? "true" : "false",
										 device->unreadable ? "true" : "false");
	}
	return service_json_append(json, capacity, used, "]");
}

size_t service_bluetooth_json(char* json, size_t capacity) {
	Pairing pairing;
	bluetooth_status(&pairing);
	char sentence[PAIRING_SENTENCE];
	char escaped[PAIRING_SENTENCE * 6];
	char target[PAIRING_ADDRESS_TEXT];
	(void)pairing_format_status(&pairing, sentence, sizeof(sentence));
	service_json_escape(escaped, sizeof(escaped), sentence);
	pairing_address_text(pairing.target.address, target);
	const bool pairing_now = pairing.state == PAIRING_PAIRING;
	size_t used = service_json_append(
		json, capacity, 0,
		"{\"state\":\"%s\",\"sentence\":\"%s\",\"target\":\"%s\","
		"\"prompt\":\"%s\",\"code\":\"%s\"",
		pairing_state_name(pairing.state), escaped, pairing_now ? target : "",
		PROMPTS[pairing_now ? pairing.prompt : PAIRING_PROMPT_NONE],
		pairing_now ? pairing.code : "");
	used = append_devices(json, capacity, used, "found", pairing.found,
						  pairing.found_count, true);
	used = append_devices(json, capacity, used, "paired", pairing.paired,
						  pairing.paired_count, false);
	used = service_json_append(json, capacity, used, "}");
	return used < capacity ? used : 0;
}

static esp_err_t status(httpd_req_t* request) {
	EXT_RAM_BSS_ATTR static char json[SERVICE_MESSAGE];
	return service_bluetooth_json(json, sizeof(json)) != 0
			   ? service_reply_json(request, json)
			   : httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
									 "Bluetooth status too large.");
}

static esp_err_t reply_pairing_conflict(httpd_req_t* request) {
	Pairing pairing;
	bluetooth_status(&pairing);
	char sentence[PAIRING_SENTENCE];
	(void)pairing_format_status(&pairing, sentence, sizeof(sentence));
	return httpd_resp_send_custom_err(request, "409 Conflict", sentence);
}

static esp_err_t reply_accepted(httpd_req_t* request) {
	httpd_resp_set_status(request, "202 Accepted");
	return service_reply_json(request, "{\"ok\":true}");
}

static bool parse_device_address(httpd_req_t* request,
								 uint8_t address[PAIRING_ADDRESS]) {
	char text[PAIRING_ADDRESS_TEXT * 3];
	return service_query_text(request, "address", text, sizeof(text)) &&
		   pairing_address_parse(text, address);
}

static esp_err_t scan(httpd_req_t* request) {
	return bluetooth_scan() ? reply_accepted(request)
							: reply_pairing_conflict(request);
}

static esp_err_t pair(httpd_req_t* request) {
	uint8_t address[PAIRING_ADDRESS];
	if (!parse_device_address(request, address)) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   ADDRESS_NEEDED);
	}
	return bluetooth_pair(address) ? reply_accepted(request)
								   : reply_pairing_conflict(request);
}

static esp_err_t confirm(httpd_req_t* request) {
	uint8_t address[PAIRING_ADDRESS];
	char same[8];
	if (!parse_device_address(request, address) ||
		!service_query_text(request, "same", same, sizeof(same)) ||
		(strcmp(same, "yes") != 0 && strcmp(same, "no") != 0)) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"Name the device with address=AA:BB:CC:DD:EE:FF and answer "
			"same=yes or same=no.");
	}
	return bluetooth_confirm(address, strcmp(same, "yes") == 0)
			   ? reply_accepted(request)
			   : reply_pairing_conflict(request);
}

static esp_err_t forget(httpd_req_t* request) {
	uint8_t address[PAIRING_ADDRESS];
	if (!parse_device_address(request, address)) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   ADDRESS_NEEDED);
	}
	if (!bluetooth_forget(address)) {
		return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
								   "No paired device has that address.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

esp_err_t service_bluetooth_register(void) {
	static const ServiceRoute routes[] = {
		{"/api/v1/bluetooth", HTTP_GET, status},
		{"/api/v1/bluetooth/scan", HTTP_POST, scan},
		{"/api/v1/bluetooth", HTTP_POST, pair},
		{"/api/v1/bluetooth/confirm", HTTP_POST, confirm},
		{"/api/v1/bluetooth", HTTP_DELETE, forget},
	};
	return service_register_routes(routes, sizeof(routes) / sizeof(routes[0]));
}
