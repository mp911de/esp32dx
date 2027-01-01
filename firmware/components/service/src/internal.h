#pragma once

#include <stdio.h>
#include <time.h>

#include "esp_http_server.h"
#include "jpeg-capacity.h"
#include "service.h"

enum {
	SERVICE_STREAMS = 4,
	SERVICE_PATH = 768,
	SERVICE_QUERY = 512,
	SERVICE_STATUS = 4096,
	SERVICE_MESSAGE = 8192,
	SERVICE_REFUSALS = 2,
	SERVICE_UPLOAD_PART = 256 * 1024,
	SERVICE_RESTORE_FAILED = -1
};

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
extern const char SERVICE_OLD_QUERY[];

esp_err_t service_register(const char* uri, httpd_method_t method,
						   esp_err_t (*handler)(httpd_req_t*));
esp_err_t service_register_routes(const ServiceRoute* routes, size_t count);
esp_err_t service_register_stream(const char* uri,
								  esp_err_t (*opened)(httpd_req_t*),
								  esp_err_t (*frame)(httpd_req_t*));
esp_err_t service_reply_json(httpd_req_t* request, const char* json);
esp_err_t service_reply_error(httpd_req_t* request, const char* status,
							  const char* sentence);
const char* service_header(httpd_req_t* request, const char* name);
bool service_decode_path(const char* text, size_t length, char* path,
						 size_t capacity);
bool service_query_int(httpd_req_t* request, const char* key, int* value);
bool service_query_text(httpd_req_t* request, const char* key, char* value,
						size_t capacity);
bool service_query_has(httpd_req_t* request, const char* key);
void service_json_escape(char* json, size_t capacity, const char* text);
size_t service_json_added(size_t capacity, size_t used, int length);
#define service_json_append(json, capacity, used, ...)                 \
	service_json_added(                                                \
		capacity, used,                                                \
		snprintf((json) + ((used) < (capacity) ? (used) : (capacity)), \
				 (used) < (capacity) ? (capacity) - (used) : 0, __VA_ARGS__))
size_t service_status_json(char* json, size_t capacity);
size_t service_wifi_json(char* json, size_t capacity);
size_t service_bluetooth_json(char* json, size_t capacity);
size_t service_job_json(char* json, size_t capacity);
size_t service_system_panel(char* json, size_t capacity);
const char* service_reset_reason(void);
bool service_storage_target(httpd_req_t* request, const char* key, char* path,
							char* resolved);
esp_err_t service_storage_bad_path(httpd_req_t* request);
bool service_storage_locate(httpd_req_t* request, char* path, char* resolved,
							const char** inside);
bool service_list_begin(httpd_req_t* request);
bool service_list_text(httpd_req_t* request, const char* text);
esp_err_t service_list_end(httpd_req_t* request);
void service_disposition(const char* path, char* header, size_t capacity);
int service_commit_upload(const char* part, const char* resolved,
						  bool create_only);
time_t service_wall_time(httpd_req_t* request);
esp_err_t service_transfer_start(void);
bool service_transfer_task(void);
esp_err_t service_transfer(httpd_req_t* request);
bool service_image_file(const char* resolved, const char* inside);
esp_err_t service_image_list(httpd_req_t* request, const char* resolved,
							 const char* inside);
esp_err_t service_image_make_folder(httpd_req_t* request, const char* resolved,
									const char* inside);
esp_err_t service_image_delete(httpd_req_t* request, const char* resolved,
							   const char* inside);
esp_err_t service_image_move(httpd_req_t* request, const char* resolved,
							 const char* inside, const char* renamed);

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
esp_err_t service_wifi_register(void);
esp_err_t service_bluetooth_register(void);
esp_err_t service_archive_jobs_register(void);
esp_err_t service_create_image(httpd_req_t* request, const char* path,
							   int size_mb);
esp_err_t service_guest_control_register(void);
esp_err_t service_socket_register(void);
esp_err_t service_translation_register(void);
bool service_translation_ready(void);
void service_translation_flush(void);
esp_err_t service_console_attach(httpd_req_t* request);
bool service_input_line(int socket, const char* text);
void service_socket_closed(int socket);
bool service_socket_ready(void);
void service_socket_flush(void);
void service_console_closed(int socket);
void service_sound_closed(int socket);
bool service_sound_ready(void);
void service_sound_flush(void);
bool service_console_ready(void);
void service_console_flush(void);
void service_archive_poll(void);
void service_input_closed(int socket);
bool service_input_ready(void);
void service_input_flush(void);
void service_input_keep(void);

typedef enum {
	SERVICE_JPEG_DONE,
	SERVICE_JPEG_NO_MEMORY,
	SERVICE_JPEG_FAILED
} ServiceJpeg;

ServiceJpeg service_port_jpeg(const uint16_t* rgb565, int width, int height,
							  uint8_t** jpeg, size_t* length, size_t* needed);
void service_port_jpeg_free(uint8_t* jpeg);
