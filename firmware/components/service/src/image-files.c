#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fat-volume.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"

enum {
	PATH = SERVICE_PATH,
	QUERY = SERVICE_QUERY,
	SENTENCE = 256,
	NAME_JSON = DISKVIEW_NAME * 2,
	STALL_SECONDS = 10,
};

static const char* const BAD_REQUEST = "400 Bad Request";
static const char* const NOT_FOUND = "404 Not Found";
static const char* const CONFLICT = "409 Conflict";

typedef struct {
	int file;
	diskview* view;
	bool writable;
	char path[QUERY];
	char sentence[SENTENCE];
} Image;

typedef struct {
	httpd_req_t* request;
	const Image* image;
	bool sent;
} Reply;

typedef struct {
	httpd_req_t* request;
	size_t remaining;
} Body;

static int read_at(void* context, uint64_t offset, void* buffer,
				   size_t length) {
	const Image* image = context;
	size_t done = 0;
	storage_lock();
	bool complete =
		lseek(image->file, (off_t)offset, SEEK_SET) == (off_t)offset;
	while (complete && done < length) {
		const ssize_t count =
			read(image->file, (char*)buffer + done, length - done);
		complete = count > 0;
		done += complete ? (size_t)count : 0;
	}
	storage_unlock();
	return complete ? 0 : -1;
}

static int write_at(void* context, uint64_t offset, const void* buffer,
					size_t length) {
	const Image* image = context;
	size_t done = 0;
	storage_lock();
	bool complete =
		lseek(image->file, (off_t)offset, SEEK_SET) == (off_t)offset;
	while (complete && done < length) {
		const ssize_t count =
			write(image->file, (const char*)buffer + done, length - done);
		complete = count > 0;
		done += complete ? (size_t)count : 0;
	}
	storage_unlock();
	return complete ? 0 : -1;
}

static void close_image(Image* image) {
	diskview_close(image->view);
	(void)close(image->file);
}

static bool open_image(httpd_req_t* request, const char* key, Image* image) {
	char name[QUERY];
	char resolved[PATH];
	struct stat details;
	if (!storage_available()) {
		(void)service_storage_bad_path(request);
		return false;
	}
	if (!service_storage_target(request, "image", name, resolved) ||
		!service_query_text(request, key, image->path, sizeof(image->path))) {
		(void)httpd_resp_send_custom_err(
			request, BAD_REQUEST,
			"Give image=/images/NAME.img and the path inside it, "
			"percent-encoded.");
		return false;
	}
	image->file = open(resolved, O_RDWR);
	image->writable = image->file >= 0;
	if (!image->writable) {
		image->file = open(resolved, O_RDONLY);
	}
	if (image->file < 0 || fstat(image->file, &details) != 0 ||
		!S_ISREG(details.st_mode)) {
		if (image->file >= 0) {
			(void)close(image->file);
		}
		(void)httpd_resp_send_custom_err(request, NOT_FOUND,
										 "No Disk image has this path.");
		return false;
	}
	image->view = diskview_open(read_at, image->writable ? write_at : NULL,
								image, (uint64_t)details.st_size,
								image->sentence, sizeof(image->sentence));
	if (image->view == NULL) {
		(void)close(image->file);
		(void)httpd_resp_send_custom_err(request, CONFLICT, image->sentence);
		return false;
	}
	return true;
}

static const char* inside(const char* path) { return path + strspn(path, "/"); }

static bool send_text(httpd_req_t* request, const char* text) {
	return httpd_resp_send_chunk(request, text, HTTPD_RESP_USE_STRLEN) ==
		   ESP_OK;
}

static bool begin_list(Reply* reply) {
	httpd_resp_set_type(reply->request, "application/json");
	httpd_resp_set_hdr(reply->request, "Cache-Control", "no-store");
	reply->sent = true;
	return send_text(reply->request, reply->image->writable
										 ? "{\"writable\":true,\"entries\":["
										 : "{\"writable\":false,\"entries\":[");
}

static int list_entry(void* context, const diskview_entry* entry) {
	Reply* reply = context;
	char name[NAME_JSON];
	char item[NAME_JSON + 128];
	const bool first = !reply->sent;
	if (first && !begin_list(reply)) {
		return -1;
	}
	service_json_escape(name, sizeof(name), entry->name);
	(void)snprintf(
		item, sizeof(item),
		"%s{\"name\":\"%s\",\"type\":\"%s\",\"size\":%u,"
		"\"modified\":\"%04u-%02u-%02uT%02u:%02u:%02u\"}",
		first ? "" : ",", name,
		(entry->attributes & DISKVIEW_FOLDER) != 0 ? "folder" : "file",
		(unsigned)entry->size, entry->year, entry->month, entry->day,
		entry->hour, entry->minute, entry->second);
	return send_text(reply->request, item) ? 0 : -1;
}

static esp_err_t list(httpd_req_t* request) {
	Image image;
	if (!open_image(request, "path", &image)) {
		return ESP_OK;
	}
	Reply reply = {.request = request, .image = &image};
	const int result =
		diskview_list(image.view, inside(image.path), list_entry, &reply,
					  image.sentence, sizeof(image.sentence));
	close_image(&image);
	if (result != 0) {
		return reply.sent ? ESP_FAIL
						  : httpd_resp_send_custom_err(request, NOT_FOUND,
													   image.sentence);
	}
	return (reply.sent || begin_list(&reply)) && send_text(request, "]}")
			   ? httpd_resp_send_chunk(request, NULL, 0)
			   : ESP_FAIL;
}

static int send_data(void* context, const void* data, size_t length) {
	Reply* reply = context;
	if (!reply->sent) {
		httpd_resp_set_type(reply->request, "application/octet-stream");
		httpd_resp_set_hdr(reply->request, "Content-Disposition", "attachment");
		reply->sent = true;
	}
	return length == 0 || httpd_resp_send_chunk(reply->request, data,
												(ssize_t)length) == ESP_OK
			   ? 0
			   : -1;
}

static esp_err_t download(httpd_req_t* request) {
	Image image;
	if (!open_image(request, "path", &image)) {
		return ESP_OK;
	}
	Reply reply = {.request = request, .image = &image};
	const int result =
		diskview_read(image.view, inside(image.path), 0, send_data, &reply,
					  image.sentence, sizeof(image.sentence));
	close_image(&image);
	if (result != 0) {
		return reply.sent ? ESP_FAIL
						  : httpd_resp_send_custom_err(request, NOT_FOUND,
													   image.sentence);
	}
	(void)send_data(&reply, NULL, 0);
	return httpd_resp_send_chunk(request, NULL, 0);
}

static int receive(void* context, void* buffer, size_t capacity, size_t* got) {
	Body* body = context;
	const TickType_t start = xTaskGetTickCount();
	*got = 0;
	while (body->remaining > 0) {
		const int count = httpd_req_recv(
			body->request, buffer,
			body->remaining < capacity ? body->remaining : capacity);
		if (count == HTTPD_SOCK_ERR_TIMEOUT &&
			xTaskGetTickCount() - start < pdMS_TO_TICKS(STALL_SECONDS * 1000)) {
			continue;
		}
		if (count <= 0) {
			return -1;
		}
		*got = (size_t)count;
		body->remaining -= (size_t)count;
		return 0;
	}
	return 0;
}

static esp_err_t reply_image_change(httpd_req_t* request, Image* image,
									int result, const char* stored) {
	char name[NAME_JSON];
	char json[NAME_JSON + 32];
	close_image(image);
	if (result != 0) {
		return httpd_resp_send_custom_err(
			request, CONFLICT,
			image->writable
				? image->sentence
				: "The Disk image is open for reading only. The File explorer "
				  "writes only while the Guest is stopped or into an image "
				  "that is not the Active image.");
	}
	service_json_escape(name, sizeof(name), stored);
	(void)snprintf(json, sizeof(json), "{\"ok\":true,\"name\":\"%s\"}", name);
	return service_reply_json(request, json);
}

static time_t wall_time(httpd_req_t* request) {
	char text[24];
	char* end = text;
	const long long seconds =
		service_query_text(request, "wall_time", text, sizeof(text))
			? strtoll(text, &end, 10)
			: 0;
	return end != text && *end == '\0' && seconds > 0 ? (time_t)seconds
													  : time(NULL);
}

static esp_err_t upload(httpd_req_t* request) {
	Image image;
	char stored[DISKVIEW_NAME] = "";
	int replace = 0;
	(void)service_query_int(request, "replace", &replace);
	if (!open_image(request, "path", &image)) {
		return ESP_OK;
	}
	Body body = {.request = request, .remaining = request->content_len};
	return reply_image_change(
		request, &image,
		diskview_write(image.view, inside(image.path), wall_time(request),
					   replace == 1, receive, &body, stored, image.sentence,
					   sizeof(image.sentence)),
		stored);
}

static esp_err_t make_folder(httpd_req_t* request) {
	Image image;
	char stored[DISKVIEW_NAME] = "";
	if (!open_image(request, "path", &image)) {
		return ESP_OK;
	}
	return reply_image_change(
		request, &image,
		diskview_make_folder(image.view, inside(image.path), wall_time(request),
							 stored, image.sentence, sizeof(image.sentence)),
		stored);
}

static esp_err_t delete(httpd_req_t* request) {
	Image image;
	if (!open_image(request, "path", &image)) {
		return ESP_OK;
	}
	return reply_image_change(
		request, &image,
		diskview_delete(image.view, inside(image.path), image.sentence,
						sizeof(image.sentence)),
		"");
}

static esp_err_t move(httpd_req_t* request) {
	Image image;
	char to[QUERY];
	char stored[DISKVIEW_NAME] = "";
	if (!service_query_text(request, "to", to, sizeof(to))) {
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST,
			"Give from=/FOLDER/NAME and to=/FOLDER/NEW, in the same "
			"folder.");
	}
	if (!open_image(request, "from", &image)) {
		return ESP_OK;
	}
	const char* from = inside(image.path);
	const char* target = inside(to);
	const char* from_name = strrchr(from, '/');
	const char* to_name = strrchr(target, '/');
	const size_t from_folder =
		from_name != NULL ? (size_t)(from_name - from) : 0;
	const size_t to_folder = to_name != NULL ? (size_t)(to_name - target) : 0;
	if (from_folder != to_folder || strncmp(from, target, from_folder) != 0) {
		close_image(&image);
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST, "A rename keeps the file in its folder.");
	}
	return reply_image_change(
		request, &image,
		diskview_rename(image.view, from,
						to_name != NULL ? to_name + 1 : target, stored,
						image.sentence, sizeof(image.sentence)),
		stored);
}

esp_err_t service_image_files_register(void) {
	if (service_config->storage_root == NULL) {
		return ESP_OK;
	}
	static const ServiceRoute routes[] = {
		{"/api/v1/image", HTTP_GET, list},
		{"/api/v1/image", HTTP_DELETE, delete},
		{"/api/v1/image/content", HTTP_GET, download},
		{"/api/v1/image/content", HTTP_PUT, upload},
		{"/api/v1/image/folder", HTTP_POST, make_folder},
		{"/api/v1/image/move", HTTP_POST, move},
	};
	return service_register_routes(routes, sizeof(routes) / sizeof(routes[0]));
}
