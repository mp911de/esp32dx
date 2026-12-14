#include <string.h>

#include "internal.h"

typedef struct {
	const char* uri;
	const char* type;
	const uint8_t* start;
	const uint32_t* length;
} Asset;

extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint32_t index_html_length asm("index_html_length");
extern const uint8_t app_css_start[] asm("_binary_app_css_start");
extern const uint32_t app_css_length asm("app_css_length");
extern const uint8_t app_js_start[] asm("_binary_app_js_start");
extern const uint32_t app_js_length asm("app_js_length");

static esp_err_t asset(httpd_req_t* request) {
	static const Asset assets[] = {
		{"/", "text/html; charset=utf-8", index_html_start, &index_html_length},
		{"/app.css", "text/css; charset=utf-8", app_css_start, &app_css_length},
		{"/app.js", "text/javascript; charset=utf-8", app_js_start,
		 &app_js_length},
	};
	const char* query = strchr(request->uri, '?');
	const size_t length =
		query != NULL ? (size_t)(query - request->uri) : strlen(request->uri);
	for (size_t index = 0; index < sizeof(assets) / sizeof(assets[0]);
		 index++) {
		if (strlen(assets[index].uri) == length &&
			strncmp(assets[index].uri, request->uri, length) == 0) {
			httpd_resp_set_type(request, assets[index].type);
			httpd_resp_set_hdr(request, "Cache-Control", "no-cache");
			return httpd_resp_send(request, (const char*)assets[index].start,
								   (ssize_t)*assets[index].length);
		}
	}
	return httpd_resp_send_404(request);
}

esp_err_t service_assets_register(void) {
	return service_register("/*", HTTP_GET, asset);
}
