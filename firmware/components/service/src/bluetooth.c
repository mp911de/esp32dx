#include <stdio.h>
#include <string.h>

#include "internal.h"
#include "radio.h"

enum { ESCAPED = PAIRING_NAME * 6, ENTRY = ESCAPED + 128 };

static const char* const PROMPTS[] = {"none", "passkey", "pin", "compare"};

static const char* const ADDRESS_NEEDED =
	"Name the device with address=AA:BB:CC:DD:EE:FF.";

static esp_err_t send_devices(httpd_req_t* request, const char* key,
							  const PairingDevice* devices, size_t count,
							  bool found) {
	char entry[ENTRY];
	(void)snprintf(entry, sizeof(entry), ",\"%s\":[", key);
	esp_err_t result = httpd_resp_sendstr_chunk(request, entry);
	for (size_t index = 0; index < count && result == ESP_OK; index++) {
		const PairingDevice* device = &devices[index];
		char address[PAIRING_ADDRESS_TEXT];
		char name[ESCAPED];
		pairing_address_text(device->address, address);
		service_json_escape(name, sizeof(name), device->name);
		char value[48];
		if (found) {
			(void)snprintf(value, sizeof(value), "\"signal\":%d",
						   device->signal);
		} else {
			(void)snprintf(value, sizeof(value),
						   "\"connected\":%s,\"unreadable\":%s",
						   device->connected ? "true" : "false",
						   device->unreadable ? "true" : "false");
		}
		(void)snprintf(entry, sizeof(entry),
					   "%s{\"address\":\"%s\",\"name\":\"%s\",\"kind\":\"%s\","
					   "%s}",
					   index > 0 ? "," : "", address, name,
					   pairing_kind_name(device->kind), value);
		result = httpd_resp_sendstr_chunk(request, entry);
	}
	return result == ESP_OK ? httpd_resp_sendstr_chunk(request, "]") : result;
}

static esp_err_t status(httpd_req_t* request) {
	Pairing pairing;
	radio_bluetooth_status(&pairing);
	char sentence[PAIRING_SENTENCE];
	char escaped[PAIRING_SENTENCE * 6];
	char target[PAIRING_ADDRESS_TEXT];
	(void)pairing_sentence(&pairing, sentence, sizeof(sentence));
	service_json_escape(escaped, sizeof(escaped), sentence);
	pairing_address_text(pairing.target.address, target);
	const bool pairing_now = pairing.state == PAIRING_PAIRING;
	char head[sizeof(escaped) + 192];
	(void)snprintf(head, sizeof(head),
				   "{\"state\":\"%s\",\"sentence\":\"%s\",\"target\":\"%s\","
				   "\"prompt\":\"%s\",\"code\":\"%s\"",
				   pairing_state_name(pairing.state), escaped,
				   pairing_now ? target : "",
				   PROMPTS[pairing_now ? pairing.prompt : PAIRING_PROMPT_NONE],
				   pairing_now ? pairing.code : "");
	httpd_resp_set_type(request, "application/json");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	esp_err_t result = httpd_resp_sendstr_chunk(request, head);
	if (result == ESP_OK) {
		result = send_devices(request, "found", pairing.found,
							  pairing.found_count, true);
	}
	if (result == ESP_OK) {
		result = send_devices(request, "paired", pairing.paired,
							  pairing.paired_count, false);
	}
	if (result == ESP_OK) {
		result = httpd_resp_sendstr_chunk(request, "}");
	}
	return result == ESP_OK ? httpd_resp_sendstr_chunk(request, NULL) : result;
}

static esp_err_t refused(httpd_req_t* request) {
	Pairing pairing;
	radio_bluetooth_status(&pairing);
	char sentence[PAIRING_SENTENCE];
	(void)pairing_sentence(&pairing, sentence, sizeof(sentence));
	return httpd_resp_send_custom_err(request, "409 Conflict", sentence);
}

static esp_err_t accepted(httpd_req_t* request) {
	httpd_resp_set_status(request, "202 Accepted");
	return service_reply_json(request, "{\"ok\":true}");
}

static bool addressed(httpd_req_t* request, uint8_t address[PAIRING_ADDRESS]) {
	char text[PAIRING_ADDRESS_TEXT * 3];
	return service_query_text(request, "address", text, sizeof(text)) &&
		   pairing_address_parse(text, address);
}

static esp_err_t scan(httpd_req_t* request) {
	return radio_bluetooth_scan() ? accepted(request) : refused(request);
}

static esp_err_t pair(httpd_req_t* request) {
	uint8_t address[PAIRING_ADDRESS];
	if (!addressed(request, address)) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   ADDRESS_NEEDED);
	}
	return radio_bluetooth_pair(address) ? accepted(request) : refused(request);
}

static esp_err_t confirm(httpd_req_t* request) {
	uint8_t address[PAIRING_ADDRESS];
	char same[8];
	if (!addressed(request, address) ||
		!service_query_text(request, "same", same, sizeof(same)) ||
		(strcmp(same, "yes") != 0 && strcmp(same, "no") != 0)) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"Name the device with address=AA:BB:CC:DD:EE:FF and answer "
			"same=yes or same=no.");
	}
	return radio_bluetooth_confirm(address, strcmp(same, "yes") == 0)
			   ? accepted(request)
			   : refused(request);
}

static esp_err_t forget(httpd_req_t* request) {
	uint8_t address[PAIRING_ADDRESS];
	if (!addressed(request, address)) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   ADDRESS_NEEDED);
	}
	if (!radio_bluetooth_forget(address)) {
		return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
								   "No paired device has that address.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

esp_err_t service_bluetooth_register(void) {
	esp_err_t result = service_register("/api/v1/bluetooth", HTTP_GET, status);
	if (result == ESP_OK) {
		result = service_register("/api/v1/bluetooth/scan", HTTP_POST, scan);
	}
	if (result == ESP_OK) {
		result = service_register("/api/v1/bluetooth", HTTP_POST, pair);
	}
	if (result == ESP_OK) {
		result =
			service_register("/api/v1/bluetooth/confirm", HTTP_POST, confirm);
	}
	if (result == ESP_OK) {
		result = service_register("/api/v1/bluetooth", HTTP_DELETE, forget);
	}
	return result;
}
