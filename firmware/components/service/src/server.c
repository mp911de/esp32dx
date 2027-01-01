#include <ctype.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "bluetooth.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"
#include "storage.h"
#include "task-stacks.h"

enum {
	CLIENT_SECONDS = 2,
	SESSIONS = 12,
	SERVER_SOCKETS = 3,
	SETUP_NAME_SOCKETS = 1
};

_Static_assert(SERVICE_TRANSFERS + SERVICE_REFUSALS < SESSIONS,
			   "the HTTP server waits on at least one session of its own");
#ifdef CONFIG_LWIP_MAX_SOCKETS
_Static_assert(CONFIG_LWIP_MAX_SOCKETS >=
				   SESSIONS + SERVER_SOCKETS + SETUP_NAME_SOCKETS,
			   "every HTTP session gets an lwIP socket beside the sockets the "
			   "HTTP server and the setup network keep open");
#endif

static const char* const TAG = "service";

httpd_handle_t service_server;
const ServiceSystem* service_system;
const ServiceConfig* service_config;
const char SERVICE_OLD_QUERY[] =
	"Put the path into the URL and the offset into Content-Range.";
static atomic_bool started;
static atomic_bool queued;
static struct {
	int socket;
	TickType_t began;
	TickType_t waited;
} patience = {.socket = -1};

enum { LINE_START, LENGTH, EXPECT, UPGRADE, TRANSFER, OTHER };
static const char* const FIELDS[] = {[LENGTH] = "content-length:",
									 [EXPECT] = "expect:100-continue",
									 [UPGRADE] = "upgrade:websocket",
									 [TRANSFER] = "transfer-encoding:"};
typedef struct {
	int socket;
	uint32_t body;
	uint8_t field;
	uint8_t matched;
	bool expected : 1;
	bool in_body : 1;
	bool stopped : 1;
} HeadScan;
static HeadScan scans[SESSIONS];

esp_err_t service_register(const char* uri, httpd_method_t method,
						   esp_err_t (*handler)(httpd_req_t*)) {
	const httpd_uri_t route = {
		.uri = uri, .method = method, .handler = handler};
	return httpd_register_uri_handler(service_server, &route);
}

esp_err_t service_register_routes(const ServiceRoute* routes, size_t count) {
	for (size_t i = 0; i < count; i++) {
		const esp_err_t result = service_register(
			routes[i].uri, routes[i].method, routes[i].handler);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

static esp_err_t receive_stream_frame(httpd_req_t* request) {
	httpd_ws_frame_t frame = {0};
	return httpd_ws_recv_frame(request, &frame, 0);
}

esp_err_t service_register_stream(const char* uri,
								  esp_err_t (*opened)(httpd_req_t*),
								  esp_err_t (*frame)(httpd_req_t*)) {
	const httpd_uri_t route = {.uri = uri,
							   .method = HTTP_GET,
							   .handler = frame ? frame : receive_stream_frame,
							   .is_websocket = true,
							   .ws_post_handshake_cb = opened};
	return httpd_register_uri_handler(service_server, &route);
}

esp_err_t service_reply_json(httpd_req_t* request, const char* json) {
	httpd_resp_set_type(request, "application/json");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	const esp_err_t result = httpd_resp_sendstr(request, json);
	(void)httpd_sess_trigger_close(request->handle,
								   httpd_req_to_sockfd(request));
	return result;
}

esp_err_t service_reply_error(httpd_req_t* request, const char* status,
							  const char* sentence) {
	if (request->method != HTTP_HEAD) {
		return httpd_resp_send_custom_err(request, status, sentence);
	}
	httpd_resp_set_status(request, status);
	httpd_resp_set_type(request, HTTPD_TYPE_TEXT);
	return httpd_resp_send(request, NULL, (ssize_t)strlen(sentence));
}

const char* service_header(httpd_req_t* request, const char* name) {
	const char* value = NULL;
	size_t length = 0;
	return httpd_req_get_hdr_value_str_ptr(request, name, &value, &length) ==
				   ESP_OK
			   ? value
			   : NULL;
}

bool service_query_int(httpd_req_t* request, const char* key, int* value) {
	const char* query = NULL;
	size_t length = 0;
	char text[16];
	if (httpd_req_get_url_query_str_ptr(request, &query, &length) != ESP_OK ||
		httpd_query_key_value(query, key, text, sizeof(text)) != ESP_OK) {
		return false;
	}
	char* end = NULL;
	const long parsed = strtol(text, &end, 10);
	if (end == text || *end != '\0' || parsed < INT16_MIN ||
		parsed > INT16_MAX) {
		return false;
	}
	*value = (int)parsed;
	return true;
}

static int hex(char digit) {
	if (digit >= '0' && digit <= '9') {
		return digit - '0';
	}
	const int lower = tolower((unsigned char)digit);
	return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
}

static bool decode(char* text) {
	char* out = text;
	for (const char* in = text; *in != '\0'; in++) {
		if (*in != '%') {
			*out++ = *in;
			continue;
		}
		const int high = hex(in[1]);
		const int low = high < 0 ? -1 : hex(in[2]);
		if (low < 0 || (high == 0 && low == 0)) {
			return false;
		}
		*out++ = (char)(high * 16 + low);
		in += 2;
	}
	*out = '\0';
	return true;
}

static bool safe(const char* path) {
	if (strchr(path, '\\') != NULL) {
		return false;
	}
	for (const char* part = path; *part != '\0';) {
		part += strspn(part, "/");
		const size_t length = strcspn(part, "/");
		if (length == 2 && strncmp(part, "..", 2) == 0) {
			return false;
		}
		part += length;
	}
	return true;
}

bool service_decode_path(const char* text, size_t length, char* path,
						 size_t capacity) {
	if (length >= capacity) {
		return false;
	}
	memcpy(path, text, length);
	path[length] = '\0';
	return decode(path) && safe(path);
}

bool service_query_text(httpd_req_t* request, const char* key, char* value,
						size_t capacity) {
	const char* query = NULL;
	size_t length = 0;
	return httpd_req_get_url_query_str_ptr(request, &query, &length) ==
			   ESP_OK &&
		   httpd_query_key_value(query, key, value, capacity) == ESP_OK &&
		   decode(value);
}

bool service_query_has(httpd_req_t* request, const char* key) {
	const char* query = NULL;
	size_t length = 0;
	char value[2];
	return httpd_req_get_url_query_str_ptr(request, &query, &length) ==
			   ESP_OK &&
		   httpd_query_key_value(query, key, value, sizeof(value)) !=
			   ESP_ERR_NOT_FOUND;
}

void service_json_escape(char* json, size_t capacity, const char* text) {
	size_t used = 0;
	for (; *text != '\0' && used + 7 < capacity; text++) {
		const unsigned char byte = (unsigned char)*text;
		if (byte == '"' || byte == '\\') {
			json[used++] = '\\';
			json[used++] = (char)byte;
		} else if (byte < 0x20) {
			used += (size_t)snprintf(json + used, 7, "\\u%04x", (unsigned)byte);
		} else {
			json[used++] = (char)byte;
		}
	}
	json[used] = '\0';
}

size_t service_json_added(size_t capacity, size_t used, int length) {
	return used >= capacity || length < 0 || (size_t)length >= capacity - used
			   ? capacity
			   : used + (size_t)length;
}

void service_clients_add(ServiceClients* clients, int socket) {
	int free_slot = -1;
	for (int slot = 0; slot < SERVICE_STREAMS; slot++) {
		if (clients->sockets[slot] == socket) {
			free_slot = -1;
			break;
		}
		if (clients->sockets[slot] == 0 && free_slot < 0) {
			free_slot = slot;
		}
	}
	if (free_slot >= 0) {
		clients->sockets[free_slot] = socket;
	}
}

bool service_clients_any(const ServiceClients* clients) {
	for (int slot = 0; slot < SERVICE_STREAMS; slot++) {
		if (clients->sockets[slot] != 0) {
			return true;
		}
	}
	return false;
}

void service_clients_remove(ServiceClients* clients, int socket) {
	for (int slot = 0; slot < SERVICE_STREAMS; slot++) {
		if (clients->sockets[slot] == socket) {
			clients->sockets[slot] = 0;
		}
	}
}

void service_clients_send(ServiceClients* clients, httpd_ws_type_t type,
						  const uint8_t* payload, size_t length) {
	for (int slot = 0; slot < SERVICE_STREAMS; slot++) {
		const int socket = clients->sockets[slot];
		if (socket == 0) {
			continue;
		}
		httpd_ws_frame_t frame = {.final = true,
								  .type = type,
								  .payload = (uint8_t*)payload,
								  .len = length};
		if (httpd_ws_send_frame_async(service_server, socket, &frame) !=
			ESP_OK) {
			service_clients_remove(clients, socket);
			service_socket_closed(socket);
			(void)httpd_sess_trigger_close(service_server, socket);
		}
	}
}

static void flush_streams(void* unused) {
	(void)unused;
	service_input_flush();
	service_sound_flush();
	service_console_flush();
	service_translation_flush();
	service_socket_flush();
	atomic_store(&queued, false);
}

void service_poll(void) {
	if (!atomic_load(&started)) {
		return;
	}
	service_archive_poll();
	if (!atomic_load(&queued) &&
		(service_input_ready() || service_sound_ready() ||
		 service_console_ready() || service_socket_ready() ||
		 service_translation_ready())) {
		atomic_store(&queued, true);
		if (httpd_queue_work(service_server, flush_streams, NULL) != ESP_OK) {
			atomic_store(&queued, false);
		}
	}
}

static bool interrupted(ssize_t count, TickType_t start) {
	return count < 0 && errno == EINTR &&
		   xTaskGetTickCount() - start < pdMS_TO_TICKS(CLIENT_SECONDS * 1000);
}

static int transferred(ssize_t count) {
	if (count >= 0) {
		return (int)count;
	}
	return errno == EAGAIN || errno == EINTR ? HTTPD_SOCK_ERR_TIMEOUT
											 : HTTPD_SOCK_ERR_FAIL;
}

static bool wait_readable(int socket) {
	const TickType_t limit = pdMS_TO_TICKS(CLIENT_SECONDS * 1000);
	const TickType_t start = xTaskGetTickCount();
	if (patience.socket != socket || start - patience.began > 2 * limit) {
		patience.socket = socket;
		patience.began = start;
		patience.waited = 0;
	}
	if (patience.waited >= limit) {
		patience.socket = -1;
		return false;
	}
	const int left = (int)pdTICKS_TO_MS(limit - patience.waited);
	struct timeval timeout = {.tv_sec = left / 1000,
							  .tv_usec = (left % 1000) * 1000};
	fd_set sockets;
	FD_ZERO(&sockets);
	FD_SET(socket, &sockets);
	(void)select(socket + 1, &sockets, NULL, NULL, &timeout);
	patience.waited += xTaskGetTickCount() - start;
	return true;
}

static HeadScan* find_scan(int socket) {
	for (size_t i = 0; i < SESSIONS; i++) {
		if (scans[i].socket == socket) {
			return &scans[i];
		}
	}
	return NULL;
}

static void scan_line(HeadScan* scan, char byte) {
	if (scan->field == LINE_START) {
		scan->field = LENGTH;
		while (scan->field < OTHER && FIELDS[scan->field][0] != byte) {
			scan->field++;
		}
		scan->matched = 1;
		return;
	}
	if (scan->field == OTHER) {
		return;
	}
	const char* rest = FIELDS[scan->field] + scan->matched;
	if ((byte == ' ' || byte == '\t') && (rest[-1] == ':' || *rest == '\0')) {
		return;
	}
	if (*rest != '\0' && *rest == byte) {
		scan->matched++;
		scan->stopped = rest[1] == '\0' &&
						(scan->field == UPGRADE || scan->field == TRANSFER);
	} else if (*rest == '\0' && scan->field == LENGTH && byte >= '0' &&
			   byte <= '9') {
		scan->body = scan->body * 10 + (uint32_t)(byte - '0');
	} else {
		scan->field = OTHER;
	}
}

static bool awaits_continue(HeadScan* scan, const char* bytes, size_t length) {
	bool awaits = false;
	while (length > 0 && !scan->stopped) {
		if (scan->in_body) {
			const size_t count = length < scan->body ? length : scan->body;
			bytes += count;
			length -= count;
			scan->body -= (uint32_t)count;
			scan->in_body = scan->body > 0;
			continue;
		}
		const char byte = (char)tolower((unsigned char)*bytes++);
		length--;
		if (byte == '\n') {
			if (scan->field == LINE_START) {
				scan->in_body = scan->body > 0;
				awaits |= scan->expected && scan->in_body;
				scan->expected = false;
			} else if (scan->field == EXPECT &&
					   FIELDS[EXPECT][scan->matched] == '\0') {
				scan->expected = true;
			}
			scan->field = LINE_START;
		} else if (byte != '\r') {
			scan_line(scan, byte);
		}
	}
	return awaits;
}

static int receive(httpd_handle_t server, int socket, char* bytes,
				   size_t length, int flags) {
	static const char CONTINUE[] = "HTTP/1.1 100 Continue\r\n\r\n";
	(void)server;
	const bool transfer = service_transfer_task();
	if (!transfer) {
		service_input_keep();
	}
	ssize_t count = -1;
	do {
		count = recv(socket, bytes, length, flags | MSG_DONTWAIT);
	} while (count < 0 && !transfer && (errno == EAGAIN || errno == EINTR) &&
			 wait_readable(socket));
	HeadScan* const scan = find_scan(socket);
	if (count > 0 && scan != NULL &&
		awaits_continue(scan, bytes, (size_t)count) &&
		send(socket, CONTINUE, sizeof(CONTINUE) - 1, 0) !=
			(ssize_t)sizeof(CONTINUE) - 1) {
		return HTTPD_SOCK_ERR_FAIL;
	}
	return transferred(count);
}

static int transmit(httpd_handle_t server, int socket, const char* bytes,
					size_t length, int flags) {
	(void)server;
	if (service_transfer_task()) {
		return transferred(send(socket, bytes, length, flags | MSG_DONTWAIT));
	}
	const TickType_t start = xTaskGetTickCount();
	size_t sent = 0;
	while (sent < length) {
		const ssize_t count = send(socket, bytes + sent, length - sent, flags);
		if (count >= 0) {
			sent += (size_t)count;
		} else if (!interrupted(count, start)) {
			return transferred(count);
		}
	}
	return (int)sent;
}

static esp_err_t opened(httpd_handle_t server, int socket) {
	patience.socket = -1;
	service_input_keep();
	HeadScan* const scan = find_scan(0);
	if (scan == NULL) {
		return ESP_FAIL;
	}
	*scan = (HeadScan){.socket = socket};
	const esp_err_t result =
		httpd_sess_set_recv_override(server, socket, receive);
	return result == ESP_OK
			   ? httpd_sess_set_send_override(server, socket, transmit)
			   : result;
}

static void closed(httpd_handle_t server, int socket) {
	(void)server;
	service_console_closed(socket);
	service_sound_closed(socket);
	service_input_closed(socket);
	service_socket_closed(socket);
	HeadScan* const scan = find_scan(socket);
	if (scan != NULL) {
		scan->socket = 0;
	}
	close(socket);
}

const char* service_reset_reason(void) {
	static const char* const names[] = {
		[ESP_RST_UNKNOWN] = "unknown",
		[ESP_RST_POWERON] = "power on",
		[ESP_RST_EXT] = "external pin",
		[ESP_RST_SW] = "software",
		[ESP_RST_PANIC] = "panic",
		[ESP_RST_INT_WDT] = "interrupt watchdog",
		[ESP_RST_TASK_WDT] = "task watchdog",
		[ESP_RST_WDT] = "watchdog",
		[ESP_RST_DEEPSLEEP] = "deep sleep",
		[ESP_RST_BROWNOUT] = "brownout",
		[ESP_RST_SDIO] = "sdio",
		[ESP_RST_USB] = "usb",
		[ESP_RST_JTAG] = "jtag",
		[ESP_RST_EFUSE] = "efuse",
		[ESP_RST_PWR_GLITCH] = "power glitch",
		[ESP_RST_CPU_LOCKUP] = "cpu lockup"};
	const esp_reset_reason_t reason = esp_reset_reason();
	return (size_t)reason < sizeof(names) / sizeof(names[0]) && names[reason]
			   ? names[reason]
			   : "unknown";
}

size_t service_status_json(char* json, size_t capacity) {
	const size_t desktop = service_screen_bytes();
	const StorageErrors errors = storage_errors();
	int length = snprintf(
		json, capacity,
		"{\"uptime_ms\":%lld,\"reset\":\"%s\","
		"\"version\":\"%s\",\"variant\":\"%s\","
		"\"storage\":{\"available\":%s,"
		"\"message\":\"%s\",\"retries\":%lu,\"saved_reads\":%lu,"
		"\"failures\":%lu,\"last_error\":{\"code\":%lu,"
		"\"sector\":%lu,\"uptime_ms\":%lu}},"
		"\"remote_desktop\":{\"on\":%s,"
		"\"bytes\":%zu},\"radio\":{\"present\":%s},"
		"\"upload_part\":%d,",
		(long long)pdTICKS_TO_MS(xTaskGetTickCount()), service_reset_reason(),
		service_config->version, service_config->variant,
		storage_available() ? "true" : "false", storage_status(),
		(unsigned long)errors.retries, (unsigned long)errors.saved_reads,
		(unsigned long)errors.failures, (unsigned long)errors.last_code,
		(unsigned long)errors.last_sector, (unsigned long)errors.last_uptime_ms,
		desktop != 0 ? "true" : "false", desktop,
		bluetooth_present() ? "true" : "false", SERVICE_UPLOAD_PART);
	if (service_config->device_status != NULL) {
		length +=
			snprintf(json + length, capacity - (size_t)length, "\"device\":");
		const size_t device = service_config->device_status(
			json + length, capacity - (size_t)length - 16);
		length += device != 0 ? (int)device
							  : snprintf(json + length,
										 capacity - (size_t)length, "null");
		json[length++] = ',';
	}
	length += snprintf(json + length, capacity - (size_t)length, "\"system\":");
	const size_t system_length = service_system->status(
		service_system->context, json + length, capacity - (size_t)length - 2);
	if (!system_length) {
		return 0;
	}
	length += (int)system_length;
	json[length] = '}';
	json[length + 1] = '\0';
	return (size_t)length + 1;
}

static esp_err_t status(httpd_req_t* request) {
	char json[SERVICE_STATUS];
	return service_status_json(json, sizeof(json)) != 0
			   ? service_reply_json(request, json)
			   : httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
									 "System status too large.");
}

esp_err_t service_start(const ServiceConfig* config,
						const ServiceSystem* system) {
	service_config = config;
	service_system = system;
	httpd_config_t server = HTTPD_DEFAULT_CONFIG();
	server.server_port = config->port;
	server.ctrl_port =
		config->control_port != 0 ? config->control_port : config->port;
	server.task_priority = PRIORITY_SERVICE_HTTP;
	server.core_id = CORE_DEVICES;
	server.stack_size = STACK_SERVICE_HTTP;
	server.max_uri_handlers = 48;
	server.max_open_sockets = SESSIONS;
	server.lru_purge_enable = true;
	server.keep_alive_enable = true;
	server.keep_alive_idle = 4;
	server.keep_alive_interval = 2;
	server.keep_alive_count = 3;
	server.uri_match_fn = httpd_uri_match_wildcard;
	server.recv_wait_timeout = CLIENT_SECONDS;
	server.send_wait_timeout = CLIENT_SECONDS;
	server.open_fn = opened;
	server.close_fn = closed;
	esp_err_t result = httpd_start(&service_server, &server);
	if (result != ESP_OK) {
		ESP_LOGE(TAG, "The HTTP server did not start: %s",
				 esp_err_to_name(result));
		return result;
	}
	static esp_err_t (*const modules[])(void) = {
		service_input_register,         service_console_register,
		service_screen_register,        service_sound_register,
		service_wifi_register,          service_bluetooth_register,
		service_guest_control_register, service_archive_jobs_register,
		service_files_register,         service_socket_register,
		service_translation_register,   service_assets_register,
	};
	(void)service_panel_add("system", "System", service_system_panel);
	result = service_register("/api/v1/status", HTTP_GET, status);
	for (size_t i = 0;
		 result == ESP_OK && i < sizeof(modules) / sizeof(modules[0]); i++) {
		result = modules[i]();
	}
	if (result == ESP_OK) {
		atomic_store(&started, true);
		ESP_LOGI(TAG, "Service interface on port %u", (unsigned)config->port);
	}
	return result;
}
