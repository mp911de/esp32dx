#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "fat-volume.h"
#include "internal.h"

enum {
	QUERY = SERVICE_QUERY,
	SENTENCE = 256,
	NAME_JSON = DISKVIEW_NAME * 2,
};

static const char* const BAD_REQUEST = "400 Bad Request";
static const char* const NOT_FOUND = "404 Not Found";
static const char* const CONFLICT = "409 Conflict";
static const char* const EXISTS = "412 Precondition Failed";

typedef struct {
	int file;
	diskview* view;
	bool writable;
	char sentence[SENTENCE];
} Image;

typedef struct {
	httpd_req_t* request;
	const Image* image;
	bool sent;
} Reply;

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

static bool may_write(const char* resolved) {
	const int file = open(resolved, O_RDWR);
	if (file >= 0) {
		(void)close(file);
	}
	return file >= 0;
}

static bool open_image(httpd_req_t* request, const char* resolved, bool writes,
					   Image* image) {
	struct stat details;
	image->file = writes ? open(resolved, O_RDWR) : -1;
	image->writable = image->file >= 0 || (!writes && may_write(resolved));
	const bool changes = writes && image->writable;
	if (image->file < 0) {
		image->file = open(resolved, O_RDONLY);
	}
	if (image->file < 0 || fstat(image->file, &details) != 0 ||
		!S_ISREG(details.st_mode)) {
		if (image->file >= 0) {
			(void)close(image->file);
		}
		(void)service_reply_error(request, NOT_FOUND,
								  "No Disk image has this path.");
		return false;
	}
	image->view = diskview_open(read_at, changes ? write_at : NULL, image,
								(uint64_t)details.st_size, image->sentence,
								sizeof(image->sentence));
	if (image->view == NULL) {
		(void)close(image->file);
		(void)service_reply_error(request, CONFLICT, image->sentence);
		return false;
	}
	if (writes && !changes) {
		close_image(image);
		(void)httpd_resp_send_custom_err(
			request, CONFLICT,
			"The Disk image is open for reading only. The File explorer "
			"writes only while the Guest is stopped or into an image "
			"that is not the Active image.");
		return false;
	}
	return true;
}

static bool begin_list(Reply* reply) {
	reply->sent = true;
	return service_list_begin(reply->request) &&
		   service_list_text(reply->request,
							 reply->image->writable
								 ? "{\"writable\":true,\"entries\":["
								 : "{\"writable\":false,\"entries\":[");
}

static int list_entry(void* context, const diskview_entry* entry) {
	Reply* reply = context;
	char name[NAME_JSON];
	char item[NAME_JSON + 128];
	const bool first = !reply->sent;
	if (reply->request->method == HTTP_HEAD) {
		reply->sent = true;
		return -1;
	}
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
	return service_list_text(reply->request, item) ? 0 : -1;
}

static bool is_file(Image* image, const char* inside) {
	diskview_file entry;
	return diskview_find(image->view, inside, &entry, image->sentence,
						 sizeof(image->sentence)) == 0;
}

static int read_reader(void* context, uint64_t offset, void* buffer,
					   size_t length) {
	return storage_reader_read(context, (off_t)offset, buffer, length) ==
				   (ssize_t)length
			   ? 0
			   : -1;
}

bool service_image_file(const char* resolved, const char* inside) {
	struct stat details;
	Image image = {.file = -1};
	StorageReader* reader = storage_reader_open(resolved);
	if (reader == NULL) {
		return false;
	}
	if (storage_reader_stat(reader, &details) == 0) {
		image.view =
			diskview_open(read_reader, NULL, reader, (uint64_t)details.st_size,
						  image.sentence, sizeof(image.sentence));
	}
	const bool found = image.view != NULL && is_file(&image, inside);
	diskview_close(image.view);
	storage_reader_close(reader);
	return found;
}

esp_err_t service_image_list(httpd_req_t* request, const char* resolved,
							 const char* inside) {
	Image image;
	if (!open_image(request, resolved, false, &image)) {
		return ESP_OK;
	}
	Reply reply = {.request = request, .image = &image};
	const int result = diskview_list(image.view, inside, list_entry, &reply,
									 image.sentence, sizeof(image.sentence));
	close_image(&image);
	if (request->method == HTTP_HEAD && (result == 0 || reply.sent)) {
		return service_list_begin(request) ? ESP_OK : ESP_FAIL;
	}
	if (result != 0) {
		return reply.sent
				   ? ESP_FAIL
				   : service_reply_error(request, NOT_FOUND, image.sentence);
	}
	return (reply.sent || begin_list(&reply)) &&
				   service_list_text(request, "]}")
			   ? service_list_end(request)
			   : ESP_FAIL;
}

static int skip_entry(void* context, const diskview_entry* entry) {
	(void)context;
	(void)entry;
	return 0;
}

static bool present(Image* image, const char* inside) {
	return is_file(image, inside) ||
		   diskview_list(image->view, inside, skip_entry, NULL, image->sentence,
						 sizeof(image->sentence)) == 0;
}

static esp_err_t refuse(httpd_req_t* request, Image* image,
						const char* status) {
	close_image(image);
	return httpd_resp_send_custom_err(request, status, image->sentence);
}

static esp_err_t reply_image_change(httpd_req_t* request, Image* image,
									int result, const char* stored) {
	char name[NAME_JSON];
	char json[NAME_JSON + 32];
	if (result != 0) {
		return refuse(request, image, CONFLICT);
	}
	close_image(image);
	service_json_escape(name, sizeof(name), stored);
	(void)snprintf(json, sizeof(json), "{\"ok\":true,\"name\":\"%s\"}", name);
	return service_reply_json(request, json);
}

time_t service_wall_time(httpd_req_t* request) {
	char text[24];
	char* end = text;
	const long long seconds =
		service_query_text(request, "wall_time", text, sizeof(text))
			? strtoll(text, &end, 10)
			: 0;
	return end != text && *end == '\0' && seconds > 0 ? (time_t)seconds
													  : time(NULL);
}

static size_t folder_length(const char* inside) {
	const char* name = strrchr(inside, '/');
	return name != NULL ? (size_t)(name - inside) : 0;
}

esp_err_t service_image_make_folder(httpd_req_t* request, const char* resolved,
									const char* inside) {
	Image image;
	char folder[QUERY];
	char stored[DISKVIEW_NAME] = "";
	if (!open_image(request, resolved, true, &image)) {
		return ESP_OK;
	}
	(void)snprintf(folder, sizeof(folder), "%.*s", (int)folder_length(inside),
				   inside);
	if (!present(&image, folder)) {
		return refuse(request, &image, NOT_FOUND);
	}
	const int result =
		diskview_make_folder(image.view, inside, service_wall_time(request),
							 stored, image.sentence, sizeof(image.sentence));
	httpd_resp_set_status(request, "201 Created");
	return reply_image_change(request, &image, result, stored);
}

esp_err_t service_image_delete(httpd_req_t* request, const char* resolved,
							   const char* inside) {
	Image image;
	if (!open_image(request, resolved, true, &image)) {
		return ESP_OK;
	}
	if (!present(&image, inside)) {
		return refuse(request, &image, NOT_FOUND);
	}
	const int result = diskview_delete(image.view, inside, image.sentence,
									   sizeof(image.sentence));
	return reply_image_change(request, &image, result, "");
}

esp_err_t service_image_move(httpd_req_t* request, const char* resolved,
							 const char* inside, const char* renamed) {
	Image image;
	char stored[DISKVIEW_NAME] = "";
	const size_t folder = folder_length(renamed);
	if (folder_length(inside) != folder ||
		strncmp(inside, renamed, folder) != 0) {
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST, "A rename keeps the file in its folder.");
	}
	if (!open_image(request, resolved, true, &image)) {
		return ESP_OK;
	}
	const char* name = renamed + folder + (renamed[folder] == '/' ? 1 : 0);
	if (!present(&image, inside)) {
		return refuse(request, &image, NOT_FOUND);
	}
	if (present(&image, renamed)) {
		(void)snprintf(image.sentence, sizeof(image.sentence),
					   "%.200s exists already.", name);
		return refuse(request, &image, EXISTS);
	}
	const int result = diskview_rename(image.view, inside, name, stored,
									   image.sentence, sizeof(image.sentence));
	return reply_image_change(request, &image, result, stored);
}
