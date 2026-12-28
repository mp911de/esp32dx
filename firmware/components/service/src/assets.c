#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "internal.h"

#ifndef RESOURCE_ROOT
#define RESOURCE_ROOT "/resources"
#endif

typedef struct {
	const char* uri;
	const char* type;
	const char* path;
} Asset;

static const Asset assets[] = {
	{"/", "text/html; charset=utf-8", RESOURCE_ROOT "/index.html.gz"},
	{"/app.css", "text/css; charset=utf-8", RESOURCE_ROOT "/app.css.gz"},
	{"/app.js", "text/javascript; charset=utf-8", RESOURCE_ROOT "/app.js.gz"},
};

static bool accepts_gzip(httpd_req_t* request) {
	char header[256];
	if (httpd_req_get_hdr_value_len(request, "Accept-Encoding") == 0) {
		return true;
	}
	if (httpd_req_get_hdr_value_str(request, "Accept-Encoding", header,
									sizeof(header)) != ESP_OK) {
		return false;
	}
	bool wildcard = false;
	char* next = NULL;
	for (char* token = strtok_r(header, ",", &next); token != NULL;
		 token = strtok_r(NULL, ",", &next)) {
		token += strspn(token, " \t");
		const size_t length = strcspn(token, " ;\t");
		const char* q = strchr(token, '=');
		const bool enabled = q == NULL || strtod(q + 1, NULL) > 0;
		if (length == 4 && strncasecmp(token, "gzip", length) == 0) {
			return enabled;
		}
		if (length == 1 && *token == '*') {
			wildcard = enabled;
		}
	}
	return wildcard;
}

static esp_err_t recovery(httpd_req_t* request) {
	httpd_resp_set_status(request, "503 Service Unavailable");
	httpd_resp_set_type(request, "text/html; charset=utf-8");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	return httpd_resp_sendstr(request,
							  "<!doctype html><title>ESP386DX recovery</title>"
							  "<h1>ESP386DX</h1><p>Web resources unavailable. "
							  "Flash the resources partition.</p>"
							  "<a href='/api/v1/status'>Device status</a>");
}

static esp_err_t serve(httpd_req_t* request, const Asset* asset, FILE* file) {
	uint32_t footer[2];
	unsigned char magic[2];
	if (fread(magic, 1, sizeof(magic), file) != sizeof(magic) ||
		magic[0] != 0x1f || magic[1] != 0x8b ||
		fseek(file, -(long)sizeof(footer), SEEK_END) != 0 ||
		fread(footer, sizeof(footer), 1, file) != 1 ||
		fseek(file, 0, SEEK_SET) != 0) {
		return recovery(request);
	}
	char tag[32];
	(void)snprintf(tag, sizeof(tag), "W/\"%08lx-%08lx\"",
				   (unsigned long)footer[0], (unsigned long)footer[1]);
	httpd_resp_set_type(request, asset->type);
	httpd_resp_set_hdr(request, "Vary", "Accept-Encoding");
	httpd_resp_set_hdr(request, "Cache-Control", "no-cache");
	httpd_resp_set_hdr(request, "ETag", tag);
	char match[64];
	if (httpd_req_get_hdr_value_str(request, "If-None-Match", match,
									sizeof(match)) == ESP_OK &&
		(strcmp(match, tag) == 0 || strcmp(match, "*") == 0)) {
		httpd_resp_set_status(request, "304 Not Modified");
		return httpd_resp_send(request, NULL, 0);
	}
	httpd_resp_set_hdr(request, "Content-Encoding", "gzip");
	char chunk[1024];
	for (;;) {
		const size_t size = fread(chunk, 1, sizeof(chunk), file);
		if (ferror(file)) {
			return ESP_FAIL;
		}
		const esp_err_t result =
			httpd_resp_send_chunk(request, chunk, (ssize_t)size);
		if (result != ESP_OK || size == 0) {
			return result;
		}
		if (feof(file)) {
			return httpd_resp_send_chunk(request, NULL, 0);
		}
	}
}

static esp_err_t asset(httpd_req_t* request) {
	const size_t length = strcspn(request->uri, "?");
	if (length == sizeof("/recovery") - 1 &&
		strncmp(request->uri, "/recovery", length) == 0) {
		return recovery(request);
	}
	for (size_t i = 0; i < sizeof(assets) / sizeof(assets[0]); i++) {
		if (strlen(assets[i].uri) != length ||
			strncmp(assets[i].uri, request->uri, length) != 0) {
			continue;
		}
		if (!accepts_gzip(request)) {
			httpd_resp_set_status(request, "406 Not Acceptable");
			httpd_resp_set_hdr(request, "Vary", "Accept-Encoding");
			return httpd_resp_sendstr(request, "Enable gzip support.");
		}
		FILE* file = fopen(assets[i].path, "rb");
		if (file == NULL) {
			return recovery(request);
		}
		const esp_err_t result = serve(request, &assets[i], file);
		(void)fclose(file);
		return result;
	}
	return httpd_req_handle_err(request, HTTPD_404_NOT_FOUND);
}

esp_err_t service_assets_register(void) {
	return service_register("/*", HTTP_GET, asset);
}
