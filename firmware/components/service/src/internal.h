#pragma once

#include "esp_http_server.h"
#include "jpeg-capacity.h"
#include "service.h"

enum { SERVICE_STREAMS = 4, SERVICE_PATH = 768, SERVICE_QUERY = 512 };

typedef struct {
	int sockets[SERVICE_STREAMS];
} ServiceClients;

typedef struct {
	const char* uri;
	httpd_method_t method;
	esp_err_t (*handler)(httpd_req_t*);
} ServiceRoute;

extern httpd_handle_t service_server;
extern const ServiceSystem* service_system;
extern const ServiceConfig* service_config;

esp_err_t service_register(const char* uri, httpd_method_t method,
						   esp_err_t (*handler)(httpd_req_t*));
esp_err_t service_register_routes(const ServiceRoute* routes, size_t count);
esp_err_t service_register_stream(const char* uri,
								  esp_err_t (*opened)(httpd_req_t*),
								  esp_err_t (*frame)(httpd_req_t*));
esp_err_t service_reply_json(httpd_req_t* request, const char* json);
bool service_query_int(httpd_req_t* request, const char* key, int* value);
bool service_query_text(httpd_req_t* request, const char* key, char* value,
						size_t capacity);
void service_json_escape(char* json, size_t capacity, const char* text);
bool service_storage_target(httpd_req_t* request, const char* key, char* path,
							char* resolved);
esp_err_t service_storage_bad_path(httpd_req_t* request);

void service_clients_add(ServiceClients* clients, int socket);
void service_clients_remove(ServiceClients* clients, int socket);
bool service_clients_any(const ServiceClients* clients);
void service_clients_send(ServiceClients* clients, httpd_ws_type_t type,
						  const uint8_t* payload, size_t length);

esp_err_t service_assets_register(void);
esp_err_t service_input_register(void);
esp_err_t service_console_register(void);
esp_err_t service_screen_register(void);
esp_err_t service_sound_register(void);
esp_err_t service_files_register(void);
esp_err_t service_image_files_register(void);
esp_err_t service_wifi_register(void);
esp_err_t service_bluetooth_register(void);
esp_err_t service_archive_jobs_register(void);
esp_err_t service_guest_control_register(void);
void service_console_closed(int socket);
void service_sound_closed(int socket);
bool service_sound_ready(void);
void service_sound_flush(void);
bool service_console_ready(void);
void service_console_flush(void);
#ifndef CONFIG_IDF_TARGET_LINUX
void service_archive_poll(void);
#endif
void service_input_closed(int socket);

typedef enum {
	SERVICE_JPEG_DONE,
	SERVICE_JPEG_NO_MEMORY,
	SERVICE_JPEG_FAILED
} ServiceJpeg;

ServiceJpeg service_port_jpeg(const uint16_t* rgb565, int width, int height,
							  uint8_t** jpeg, size_t* length, size_t* needed);
void service_port_jpeg_free(uint8_t* jpeg);
