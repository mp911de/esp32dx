#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "internal.h"
#include "storage.h"

static esp_err_t reset(httpd_req_t* request) {
	service_system->reset(service_system->context);
	return service_reply_json(request, "{\"ok\":true}");
}

static bool query_has_key(httpd_req_t* request, const char* key) {
	const char* query = NULL;
	size_t length = 0;
	char value[SERVICE_QUERY];
	return httpd_req_get_url_query_str_ptr(request, &query, &length) ==
			   ESP_OK &&
		   httpd_query_key_value(query, key, value, sizeof(value)) !=
			   ESP_ERR_NOT_FOUND;
}

static bool parse_boolean_flag(httpd_req_t* request, const char* key,
							   bool* enabled) {
	char value[2];
	if (!query_has_key(request, key)) {
		*enabled = false;
		return true;
	}
	if (!service_query_text(request, key, value, sizeof(value)) ||
		(strcmp(value, "0") && strcmp(value, "1"))) {
		return false;
	}
	*enabled = value[0] == '1';
	return true;
}

static esp_err_t media(httpd_req_t* request) {
	char name[8] = "";
	char path[SERVICE_QUERY] = "";
	char resolved[SERVICE_PATH];
	const bool named = service_query_text(request, "drive", name, sizeof(name));
	const bool floppy = named && strcmp(name, "floppy") == 0;
	if (!floppy && (!named || strcmp(name, "cdrom") != 0)) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   "Name the drive with drive=floppy or "
								   "drive=cdrom.");
	}
	const ServiceDrive drive =
		floppy ? SERVICE_DRIVE_FLOPPY : SERVICE_DRIVE_CDROM;
	char expected[SERVICE_QUERY];
	const bool guarded = request->method == HTTP_PUT;
	if (guarded &&
		(!service_query_text(request, "expected", expected, sizeof(expected)) ||
		 !expected[0] ||
		 (!floppy && strcmp(expected, "empty") != 0 &&
		  strncmp(expected, "/discs/", 7) != 0))) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   "Expected media missing.");
	}
	const char* file = NULL;
	bool folder = false;
	if (query_has_key(request, "path")) {
		struct stat details;
		if (!service_storage_target(request, "path", path, resolved) ||
			!path[0] || strcmp(resolved, service_config->storage_root) == 0) {
			return service_storage_bad_path(request);
		}
		if (stat(resolved, &details) != 0 ||
			(!S_ISREG(details.st_mode) && !S_ISDIR(details.st_mode))) {
			return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
									   "No file or folder has this path.");
		}
		folder = S_ISDIR(details.st_mode);
		file = resolved;
	}
	if ((!guarded || !floppy || !file) &&
		(query_has_key(request, "read_write") ||
		 query_has_key(request, "fork"))) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   "Flags require a guarded floppy mount.");
	}
	if (guarded && floppy) {
		bool writable = false, fork = false;
		if (!parse_boolean_flag(request, "read_write", &writable) ||
			!parse_boolean_flag(request, "fork", &fork)) {
			return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
									   "Expected 0 or 1 for floppy flags.");
		}
		char revision[SERVICE_REVISION];
		if (!service_system->floppy ||
			!service_system->floppy(service_system->context, file, expected,
									writable, fork, revision)) {
			return httpd_resp_send_custom_err(
				request, "409 Conflict",
				"Drive A changed or is busy. Run edx floppy eject before "
				"changing image access.");
		}
		char receipt[64];
		(void)snprintf(receipt, sizeof(receipt),
					   "{\"ok\":true,\"revision\":\"%s\"}", revision);
		return service_reply_json(request, receipt);
	}
	if (guarded && (strcmp(expected, "empty") == 0) != (file != NULL)) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"Expected a mount into an empty drive or a matching eject.");
	}
	if (folder && !floppy) {
		StorageHold* probe = storage_hold(file);
		if (!probe) {
			return httpd_resp_send_custom_err(request, "409 Conflict",
											  "Folder in use.");
		}
		storage_release(probe);
	}
	if (!service_system->insert(service_system->context, drive, file,
								guarded ? (file ? "" : expected) : NULL)) {
		if (guarded) {
			return httpd_resp_send_custom_err(
				request, "409 Conflict",
				"The disc changed or a change is pending.");
		}
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   "The drive did not take the media.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

static esp_err_t eject_optical(httpd_req_t* request) {
	if (!service_config->eject_optical()) {
		return httpd_resp_send_custom_err(
			request, "409 Conflict",
			"USB optical drive unavailable or locked.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

esp_err_t service_guest_control_register(void) {
	if (service_config->eject_optical != NULL) {
		const esp_err_t eject =
			service_register("/api/v1/optical/eject", HTTP_POST, eject_optical);
		if (eject != ESP_OK) {
			return eject;
		}
	}
	const esp_err_t result =
		service_system->reset != NULL
			? service_register("/api/v1/guest/reset", HTTP_POST, reset)
			: ESP_OK;
	if (result != ESP_OK || service_system->insert == NULL) {
		return result;
	}
	const esp_err_t registered =
		service_register("/api/v1/guest/media", HTTP_POST, media);
	return registered == ESP_OK
			   ? service_register("/api/v1/guest/media", HTTP_PUT, media)
			   : registered;
}
