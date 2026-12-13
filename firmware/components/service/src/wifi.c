#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"

enum { NETWORKS = 16, ESCAPED = SERVICE_WIFI_SSID * 6, REPLY = 768 };

static const char* const STATES[] = {"absent", "setup", "joining", "joined",
									 "failed"};

static atomic_bool started;

bool service_wifi_address(char* address, size_t capacity) {
	if (!atomic_load(&started)) {
		return false;
	}
	ServiceWifiStatus wifi = {0};
	service_port_wifi_status(&wifi);
	if (wifi.state != SERVICE_WIFI_JOINED || wifi.address[0] == '\0') {
		return false;
	}
	(void)snprintf(address, capacity, "%s", wifi.address);
	return true;
}

static esp_err_t status(httpd_req_t* request) {
	ServiceWifiStatus wifi = {0};
	service_port_wifi_status(&wifi);
	char ssid[ESCAPED];
	char setup[ESCAPED];
	char error[ESCAPED];
	service_json_escape(ssid, sizeof(ssid), wifi.ssid);
	service_json_escape(setup, sizeof(setup), wifi.setup_network);
	service_json_escape(error, sizeof(error),
						wifi.error != NULL ? wifi.error : "");
	char json[REPLY];
	(void)snprintf(json, sizeof(json),
				   "{\"state\":\"%s\",\"ssid\":\"%s\",\"address\":\"%s\","
				   "\"setup_network\":\"%s\",\"error\":\"%s\"}",
				   STATES[wifi.state], ssid, wifi.address, setup, error);
	return service_reply_json(request, json);
}

static esp_err_t networks(httpd_req_t* request) {
	static ServiceWifiNetwork found[NETWORKS];
	const size_t count = service_port_wifi_scan(found, NETWORKS);
	httpd_resp_set_type(request, "application/json");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	esp_err_t result = httpd_resp_sendstr_chunk(request, "{\"networks\":[");
	for (size_t index = 0; index < count && result == ESP_OK; index++) {
		char ssid[ESCAPED];
		service_json_escape(ssid, sizeof(ssid), found[index].ssid);
		char entry[ESCAPED + 64];
		(void)snprintf(entry, sizeof(entry),
					   "%s{\"ssid\":\"%s\",\"signal\":%d,\"secured\":%s}",
					   index > 0 ? "," : "", ssid, found[index].signal,
					   found[index].secured ? "true" : "false");
		result = httpd_resp_sendstr_chunk(request, entry);
	}
	if (result == ESP_OK) {
		result = httpd_resp_sendstr_chunk(request, "]}");
	}
	return result == ESP_OK ? httpd_resp_sendstr_chunk(request, NULL) : result;
}

static esp_err_t join(httpd_req_t* request) {
	char ssid[SERVICE_WIFI_SSID * 3];
	char password[SERVICE_WIFI_PASSWORD] = {0};
	if (!service_query_text(request, "ssid", ssid, sizeof(ssid)) ||
		ssid[0] == '\0' || strlen(ssid) >= SERVICE_WIFI_SSID) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"Name the network with ssid=NAME, percent-encoded, 1 to 32 bytes.");
	}
	if (request->content_len >= sizeof(password)) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"The password is the request body, at most 63 bytes.");
	}
	size_t received = 0;
	while (received < request->content_len) {
		const int count = httpd_req_recv(request, password + received,
										 request->content_len - received);
		if (count <= 0) {
			return ESP_FAIL;
		}
		received += (size_t)count;
	}
	const bool accepted = service_port_wifi_join(ssid, password);
	memset(password, 0, sizeof(password));
	if (!accepted) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"A secured network needs a password of 8 to 63 characters.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

static esp_err_t forget(httpd_req_t* request) {
	service_port_wifi_forget();
	return service_reply_json(request, "{\"ok\":true}");
}

static esp_err_t missing(httpd_req_t* request, httpd_err_code_t code) {
	char portal[32];
	if (!service_port_wifi_portal(httpd_req_to_sockfd(request), portal,
								  sizeof(portal))) {
		return httpd_resp_send_err(request, code, NULL);
	}
	httpd_resp_set_status(request, "302 Found");
	httpd_resp_set_hdr(request, "Location", portal);
	return httpd_resp_sendstr(request, "Wi-Fi setup of the esp386dx.");
}

esp_err_t service_wifi_register(void) {
	esp_err_t result = service_register("/api/v1/wifi", HTTP_GET, status);
	if (result == ESP_OK) {
		result = service_register("/api/v1/wifi/networks", HTTP_GET, networks);
	}
	if (result == ESP_OK) {
		result = service_register("/api/v1/wifi", HTTP_POST, join);
	}
	if (result == ESP_OK) {
		result = service_register("/api/v1/wifi", HTTP_DELETE, forget);
	}
	if (result == ESP_OK) {
		result = httpd_register_err_handler(service_server, HTTPD_404_NOT_FOUND,
											missing);
	}
	if (result == ESP_OK) {
		service_port_wifi_start();
		atomic_store(&started, true);
	}
	return result;
}
