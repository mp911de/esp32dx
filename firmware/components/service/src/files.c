#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"

enum {
	PATH = SERVICE_PATH,
	QUERY = SERVICE_QUERY,
	CHUNK = 16384,
	NAME = 256,
	IMAGE_NAME = 64,
	IMAGE_MB_MAX = 2047,
	STALL_SECONDS = 10,
	FOLDER_MODE = 0775,
	FILE_MODE = 0664,
	RESTORE_FAILED = -1,
};

static const char* const BAD_REQUEST = "400 Bad Request";
static const char* const NOT_FOUND = "404 Not Found";
static const char* const CONFLICT = "409 Conflict";
static const char* const FAILED = "500 Internal Server Error";
static const char* const IMAGES = "/images";
static const char* const DISCS = "/discs";
static const char PART[] = "ESP386.TMP";
static const char KEPT[] = "ESP386.BAK";

static esp_err_t failed(httpd_req_t* request, int reason, const char* status,
						const char* sentence) {
	return reason == EBUSY
			   ? httpd_resp_send_custom_err(request, CONFLICT,
											"In use by the Guest.")
			   : httpd_resp_send_custom_err(request, status, sentence);
}

static bool storage_path(char* resolved, const char* folder, const char* name) {
	const int written =
		snprintf(resolved, PATH, "%s%s%s%s", service_config->storage_root,
				 folder, name[0] != '\0' ? "/" : "", name);
	return written > 0 && written < PATH && storage_public_path(resolved);
}

static bool resolve(const char* path, char* resolved) {
	while (*path == '/') {
		path++;
	}
	size_t length = strlen(path);
	while (length > 0 && path[length - 1] == '/') {
		length--;
	}
	const int written =
		snprintf(resolved, PATH, "%s%s%.*s", service_config->storage_root,
				 length > 0 ? "/" : "", (int)length, path);
	return written > 0 && written < PATH - (int)strlen(PART) &&
		   storage_public_path(resolved);
}

bool service_storage_target(httpd_req_t* request, const char* key, char* path,
							char* resolved) {
	return storage_available() &&
		   service_query_text(request, key, path, QUERY) &&
		   resolve(path, resolved);
}

esp_err_t service_storage_locked(httpd_req_t* request) {
	return httpd_resp_send_custom_err(request, "423 Locked",
									  "In use by the Guest.");
}

esp_err_t service_storage_bad_path(httpd_req_t* request) {
	if (!storage_available()) {
		return httpd_resp_send_custom_err(request, "503 Service Unavailable",
										  storage_status());
	}
	return httpd_resp_send_custom_err(
		request, BAD_REQUEST,
		"Give a public storage path as path=/folder/name, percent-encoded.");
}

static bool send_text(httpd_req_t* request, const char* text) {
	return text[0] == '\0' ||
		   httpd_resp_send_chunk(request, text, HTTPD_RESP_USE_STRLEN) ==
			   ESP_OK;
}

static bool send_escaped(httpd_req_t* request, const char* text) {
	char escaped[NAME];
	size_t used = 0;
	bool sent = true;
	for (size_t index = 0; sent && text[index] != '\0'; index++) {
		const unsigned char byte = (unsigned char)text[index];
		if (byte == '"' || byte == '\\') {
			escaped[used++] = '\\';
			escaped[used++] = (char)byte;
		} else if (byte < 0x20) {
			used +=
				(size_t)snprintf(escaped + used, 7, "\\u%04x", (unsigned)byte);
		} else {
			escaped[used++] = (char)byte;
		}
		if (used > sizeof(escaped) - 8) {
			escaped[used] = '\0';
			sent = send_text(request, escaped);
			used = 0;
		}
	}
	escaped[used] = '\0';
	return sent && (used == 0 || send_text(request, escaped));
}

enum { VISIT_FAILED = -1, VISIT_SKIPPED = 0, VISIT_SENT = 1 };

typedef int Visit(httpd_req_t* request, bool first, const char* name,
				  const struct stat* details);

static bool each_entry(httpd_req_t* request, const char* resolved, Visit* visit,
					   bool* sent) {
	DIR* folder = opendir(resolved);
	if (folder == NULL) {
		return false;
	}
	bool first = true;
	const struct dirent* item = NULL;
	while (*sent && (item = readdir(folder)) != NULL) {
		if (item->d_name[0] == '.' || strlen(item->d_name) >= NAME) {
			continue;
		}
		char child[PATH + NAME + 1];
		struct stat details;
		(void)snprintf(child, sizeof(child), "%s/%s", resolved, item->d_name);
		if (!storage_public_path(child) || stat(child, &details) != 0) {
			continue;
		}
		const int visited = visit(request, first, item->d_name, &details);
		*sent = visited != VISIT_FAILED;
		first = first && visited != VISIT_SENT;
	}
	(void)closedir(folder);
	return true;
}

static int sent_or_failed(bool sent) {
	return sent ? VISIT_SENT : VISIT_FAILED;
}

static int send_entry(httpd_req_t* request, bool first, const char* name,
					  const struct stat* details) {
	char numbers[96];
	if (!send_text(request, first ? "{\"name\":\"" : ",{\"name\":\"") ||
		!send_escaped(request, name)) {
		return VISIT_FAILED;
	}
	if (S_ISDIR(details->st_mode)) {
		return sent_or_failed(send_text(request, "\",\"type\":\"folder\"}"));
	}
	(void)snprintf(numbers, sizeof(numbers),
				   "\",\"type\":\"file\",\"size\":%lld,\"modified\":%lld}",
				   (long long)details->st_size, (long long)details->st_mtime);
	return sent_or_failed(send_text(request, numbers));
}

static esp_err_t list(httpd_req_t* request) {
	char path[QUERY];
	char resolved[PATH];
	if (!service_storage_target(request, "path", path, resolved)) {
		return service_storage_bad_path(request);
	}
	struct stat details;
	if (stat(resolved, &details) != 0 || !S_ISDIR(details.st_mode)) {
		return httpd_resp_send_custom_err(request, NOT_FOUND,
										  "No folder has this path.");
	}
	httpd_resp_set_type(request, "application/json");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	bool sent = send_text(request, "{\"path\":\"") &&
				send_escaped(request, path[0] == '\0' ? "/" : path) &&
				send_text(request, "\",\"entries\":[");
	const bool found = each_entry(request, resolved, send_entry, &sent);
	uint64_t total = 0;
	uint64_t unused = 0;
	(void)storage_card(&total, &unused);
	char card[80];
	(void)snprintf(card, sizeof(card), "],\"total\":%llu,\"free\":%llu}",
				   (unsigned long long)total, (unsigned long long)unused);
	return found && sent && send_text(request, card)
			   ? httpd_resp_send_chunk(request, NULL, 0)
			   : ESP_FAIL;
}

static void disposition(const char* resolved, char* header, size_t capacity) {
	const char* name = strrchr(resolved, '/');
	name = name != NULL ? name + 1 : resolved;
	size_t used =
		(size_t)snprintf(header, capacity, "attachment; filename*=UTF-8''");
	for (const unsigned char* in = (const unsigned char*)name;
		 *in != '\0' && used + 4 < capacity; in++) {
		if (isalnum(*in) || *in == '.' || *in == '-' || *in == '_') {
			header[used++] = (char)*in;
		} else {
			used += (size_t)snprintf(header + used, 4, "%%%02X", (unsigned)*in);
		}
	}
	header[used] = '\0';
}

static esp_err_t download(httpd_req_t* request) {
	char path[QUERY];
	char resolved[PATH];
	char header[NAME * 3 + 32];
	struct stat details;
	if (!service_storage_target(request, "path", path, resolved)) {
		return service_storage_bad_path(request);
	}
	storage_lock();
	const bool locked = storage_writing(resolved);
	const int file =
		!locked && stat(resolved, &details) == 0 && S_ISREG(details.st_mode)
			? open(resolved, O_RDONLY)
			: -1;
	storage_unlock();
	if (locked) {
		return service_storage_locked(request);
	}
	char* chunk = file >= 0 ? malloc(CHUNK) : NULL;
	if (chunk == NULL) {
		if (file >= 0) {
			(void)close(file);
			return httpd_resp_send_custom_err(request, FAILED,
											  "Out of memory.");
		}
		return httpd_resp_send_custom_err(request, NOT_FOUND,
										  "No file has this path.");
	}
	disposition(resolved, header, sizeof(header));
	httpd_resp_set_type(request, "application/octet-stream");
	httpd_resp_set_hdr(request, "Content-Disposition", header);
	esp_err_t result = ESP_OK;
	ssize_t length = 0;
	do {
		storage_lock();
		length = read(file, chunk, CHUNK);
		storage_unlock();
		if (length > 0) {
			result = httpd_resp_send_chunk(request, chunk, length);
		}
	} while (length > 0 && result == ESP_OK);
	(void)close(file);
	free(chunk);
	if (length < 0 || result != ESP_OK) {
		return ESP_FAIL;
	}
	return httpd_resp_send_chunk(request, NULL, 0);
}

static bool write_all(int file, const char* bytes, size_t length) {
	while (length > 0) {
		storage_lock();
		const ssize_t written = write(file, bytes, length);
		storage_unlock();
		if (written <= 0) {
			return false;
		}
		bytes += written;
		length -= (size_t)written;
	}
	return true;
}

static void sibling_path(char* path, const char* resolved, const char* name) {
	const int prefix = (int)(strrchr(resolved, '/') + 1 - resolved);
	(void)snprintf(path, PATH, "%.*s%s", prefix, resolved, name);
}

static int commit_upload(const char* part, const char* resolved,
						 bool create_only) {
	if (create_only) {
		struct stat details;
		if (stat(resolved, &details) == 0) {
			return EEXIST;
		}
		if (errno != ENOENT) {
			return errno;
		}
	}
	char kept[PATH];
	sibling_path(kept, resolved, KEPT);
	int reason = rename(part, resolved) == 0 ? 0 : errno;
	if (reason == EEXIST && !create_only) {
		if (rename(resolved, kept) != 0) {
			reason = errno;
		} else if (rename(part, resolved) != 0) {
			reason = errno;
			if (rename(kept, resolved) != 0) {
				reason = RESTORE_FAILED;
			}
		} else {
			reason = 0;
			(void)unlink(kept);
		}
	}
	return reason;
}

static esp_err_t receive_file(httpd_req_t* request, bool create_only) {
	char path[QUERY];
	char resolved[PATH];
	char part[PATH];
	struct stat details;
	if (!service_storage_target(request, "path", path, resolved) ||
		path[strspn(path, "/")] == '\0') {
		return service_storage_bad_path(request);
	}
	sibling_path(part, resolved, PART);
	storage_lock();
	const bool folder =
		stat(resolved, &details) == 0 && S_ISDIR(details.st_mode);
	const int file =
		folder ? -1 : open(part, O_WRONLY | O_CREAT | O_EXCL, FILE_MODE);
	const int reason = errno;
	storage_unlock();
	if (folder) {
		return httpd_resp_send_custom_err(
			request, CONFLICT,
			"A folder has this path. Upload to a file name inside it.");
	}
	if (file < 0 && reason == EEXIST) {
		return httpd_resp_send_custom_err(
			request, CONFLICT, "The temporary upload file already exists.");
	}
	char* chunk = file >= 0 ? malloc(CHUNK) : NULL;
	if (chunk == NULL) {
		if (file >= 0) {
			(void)close(file);
			(void)unlink(part);
		}
		return failed(request, file < 0 ? reason : 0, NOT_FOUND,
					  "The file cannot be created. Its folder must exist.");
	}
	size_t remaining = request->content_len;
	size_t buffered = 0;
	bool complete = true;
	TickType_t progress = xTaskGetTickCount();
	while (complete && remaining > 0) {
		const size_t space = CHUNK - buffered;
		const int received = httpd_req_recv(
			request, chunk + buffered, remaining < space ? remaining : space);
		if (received == HTTPD_SOCK_ERR_TIMEOUT) {
			complete = xTaskGetTickCount() - progress <
					   pdMS_TO_TICKS(STALL_SECONDS * 1000);
			continue;
		}
		if (received <= 0) {
			complete = false;
			break;
		}
		buffered += (size_t)received;
		remaining -= (size_t)received;
		if (buffered == CHUNK || remaining == 0) {
			complete = write_all(file, chunk, buffered);
			buffered = 0;
		}
		progress = xTaskGetTickCount();
	}
	free(chunk);
	storage_lock();
	complete = close(file) == 0 && complete;
	const int result =
		complete ? commit_upload(part, resolved, create_only) : EIO;
	if (result != 0) {
		(void)unlink(part);
	}
	storage_unlock();
	if (result != 0) {
		if (create_only && result == EEXIST) {
			return httpd_resp_send_custom_err(request, CONFLICT,
											  "This path exists already.");
		}
		if (result == RESTORE_FAILED) {
			return httpd_resp_send_custom_err(
				request, FAILED,
				"The upload failed and the original file could not "
				"be restored.");
		}
		return failed(request, result, FAILED,
					  "The upload did not complete. The file is unchanged.");
	}
	char json[64];
	(void)snprintf(json, sizeof(json), "{\"ok\":true,\"size\":%llu}",
				   (unsigned long long)request->content_len);
	return service_reply_json(request, json);
}

static esp_err_t upload(httpd_req_t* request) {
	return receive_file(request, false);
}

static esp_err_t create_file(httpd_req_t* request) {
	return receive_file(request, true);
}

static esp_err_t make_folder(httpd_req_t* request) {
	char path[QUERY];
	char resolved[PATH];
	if (!service_storage_target(request, "path", path, resolved)) {
		return service_storage_bad_path(request);
	}
	storage_lock();
	const int made = mkdir(resolved, FOLDER_MODE);
	const int reason = errno;
	storage_unlock();
	if (made != 0) {
		return reason == EEXIST
				   ? httpd_resp_send_custom_err(request, CONFLICT,
												"This path exists already.")
				   : failed(request, reason, NOT_FOUND,
							"The folder cannot be created. Its parent must "
							"exist.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

static esp_err_t move(httpd_req_t* request) {
	char path[QUERY];
	char from[PATH];
	char to[PATH];
	struct stat details;
	if (!service_storage_target(request, "from", path, from) ||
		path[strspn(path, "/")] == '\0' ||
		!service_storage_target(request, "to", path, to) ||
		path[strspn(path, "/")] == '\0') {
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST,
			"Give from=/old and to=/new, percent-encoded, without "
			"'..' and without a backslash.");
	}
	storage_lock();
	const bool missing = stat(from, &details) != 0;
	const bool taken = stat(to, &details) == 0;
	const bool moved = !missing && !taken && rename(from, to) == 0;
	const int reason = errno;
	storage_unlock();
	if (missing) {
		return httpd_resp_send_custom_err(
			request, NOT_FOUND, "Nothing has the path given as from.");
	}
	if (taken) {
		return httpd_resp_send_custom_err(
			request, CONFLICT,
			"The path given as to exists already. Nothing is overwritten.");
	}
	if (!moved) {
		return failed(
			request, reason, NOT_FOUND,
			"The move failed. The folder of the new path must exist.");
	}
	return service_reply_json(request, "{\"ok\":true}");
}

static bool directory_empty(const char* resolved) {
	DIR* folder = opendir(resolved);
	if (folder == NULL) {
		return false;
	}
	const struct dirent* item = NULL;
	bool nothing = true;
	while (nothing && (item = readdir(folder)) != NULL) {
		nothing =
			strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0;
	}
	(void)closedir(folder);
	return nothing;
}

static esp_err_t delete(httpd_req_t* request) {
	char path[QUERY];
	char resolved[PATH];
	struct stat details;
	if (!service_storage_target(request, "path", path, resolved) ||
		path[strspn(path, "/")] == '\0') {
		return service_storage_bad_path(request);
	}
	storage_lock();
	const bool found = stat(resolved, &details) == 0;
	const bool folder = found && S_ISDIR(details.st_mode);
	const bool full = folder && !directory_empty(resolved);
	const bool removed =
		found && !full && (folder ? rmdir(resolved) : unlink(resolved)) == 0;
	const int reason = errno;
	storage_unlock();
	if (!found) {
		return httpd_resp_send_custom_err(request, NOT_FOUND,
										  "Nothing has this path.");
	}
	if (full) {
		return httpd_resp_send_custom_err(
			request, CONFLICT,
			"The folder is not empty. Delete its contents first.");
	}
	return removed ? service_reply_json(request, "{\"ok\":true}")
				   : failed(request, reason, FAILED, "The delete failed.");
}

static bool image_name(const char* name) {
	const size_t length = strlen(name);
	return length > 4 && length < IMAGE_NAME &&
		   strcmp(name + length - 4, ".img") == 0 && name[0] != '.' &&
		   strspn(name,
				  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz01234567"
				  "89._-") == length;
}

static int send_image(httpd_req_t* request, bool first, const char* name,
					  const struct stat* details) {
	char item[IMAGE_NAME + 64];
	if (S_ISDIR(details->st_mode) || !image_name(name)) {
		return VISIT_SKIPPED;
	}
	(void)snprintf(item, sizeof(item), "%s{\"name\":\"%s\",\"size\":%lld}",
				   first ? "" : ",", name, (long long)details->st_size);
	return sent_or_failed(send_text(request, item));
}

static esp_err_t images(httpd_req_t* request) {
	if (!storage_available()) {
		return service_storage_bad_path(request);
	}
	char resolved[PATH];
	char active[IMAGE_NAME];
	if (!storage_path(resolved, IMAGES, "")) {
		return service_storage_bad_path(request);
	}
	struct stat details;
	if (stat(resolved, &details) != 0 || !S_ISDIR(details.st_mode)) {
		return httpd_resp_send_custom_err(request, FAILED,
										  "The images folder cannot be read.");
	}
	(void)storage_active(active, sizeof(active));
	httpd_resp_set_type(request, "application/json");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	bool sent = send_text(request, "{\"active\":\"") &&
				send_text(request, active) &&
				send_text(request, "\",\"images\":[");
	const bool found = each_entry(request, resolved, send_image, &sent);
	return found && sent && send_text(request, "]}")
			   ? httpd_resp_send_chunk(request, NULL, 0)
			   : ESP_FAIL;
}

static esp_err_t create_image(httpd_req_t* request) {
	if (!storage_available()) {
		return service_storage_bad_path(request);
	}
	char name[IMAGE_NAME];
	char resolved[PATH];
	int megabytes = 0;
	if (!service_query_text(request, "name", name, sizeof(name)) ||
		!image_name(name) ||
		!service_query_int(request, "size_mb", &megabytes) || megabytes < 1 ||
		megabytes > IMAGE_MB_MAX) {
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST,
			"Give name=NAME.img with letters, digits, '.', '_' and "
			"'-' only, and size_mb=1..2047.");
	}
	if (!storage_path(resolved, IMAGES, name)) {
		return service_storage_bad_path(request);
	}
	storage_lock();
	const int file = open(resolved, O_WRONLY | O_CREAT | O_EXCL, FILE_MODE);
	const int reason = errno;
	storage_unlock();
	if (file < 0) {
		return reason == EEXIST
				   ? httpd_resp_send_custom_err(
						 request, CONFLICT,
						 "A Disk image has this name already.")
				   : httpd_resp_send_custom_err(
						 request, FAILED, "The Disk image cannot be created.");
	}
	char* zeros = calloc(1, CHUNK);
	bool complete = zeros != NULL;
	for (long long remaining = (long long)megabytes * 1024 * 1024;
		 complete && remaining > 0; remaining -= CHUNK) {
		complete = write_all(file, zeros, CHUNK);
	}
	free(zeros);
	storage_lock();
	complete = close(file) == 0 && complete;
	if (!complete) {
		(void)unlink(resolved);
	}
	storage_unlock();
	if (!complete) {
		return httpd_resp_send_custom_err(
			request, FAILED,
			"The Disk image could not be written in full. It was removed.");
	}
	char json[IMAGE_NAME + 64];
	(void)snprintf(json, sizeof(json),
				   "{\"ok\":true,\"name\":\"%s\",\"size\":%lld}", name,
				   (long long)megabytes * 1024 * 1024);
	return service_reply_json(request, json);
}

static esp_err_t select_image(httpd_req_t* request) {
	if (!storage_available()) {
		return service_storage_bad_path(request);
	}
	char name[IMAGE_NAME + 1];
	char resolved[PATH];
	struct stat details;
	if (!service_query_text(request, "name", name, IMAGE_NAME) ||
		!image_name(name)) {
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST,
			"Give name=NAME.img, the name of an existing Disk image.");
	}
	if (!storage_path(resolved, IMAGES, name)) {
		return service_storage_bad_path(request);
	}
	storage_lock();
	const bool found =
		stat(resolved, &details) == 0 && S_ISREG(details.st_mode);
	storage_unlock();
	const bool recorded = found && storage_choose(name) == 0;
	if (!found) {
		return httpd_resp_send_custom_err(request, NOT_FOUND,
										  "No Disk image has this name.");
	}
	return recorded ? service_reply_json(request, "{\"ok\":true}")
					: httpd_resp_send_custom_err(
						  request, FAILED, "The choice could not be recorded.");
}

esp_err_t service_files_register(void) {
	if (service_config->storage_root == NULL) {
		return ESP_OK;
	}
	char resolved[PATH];
	if (storage_path(resolved, IMAGES, "")) {
		(void)mkdir(resolved, FOLDER_MODE);
	}
	if (storage_path(resolved, DISCS, "")) {
		(void)mkdir(resolved, FOLDER_MODE);
	}
	static const ServiceRoute routes[] = {
		{"/api/v1/files", HTTP_GET, list},
		{"/api/v1/files", HTTP_DELETE, delete},
		{"/api/v1/files/content", HTTP_GET, download},
		{"/api/v1/files/content", HTTP_PUT, upload},
		{"/api/v1/files/create", HTTP_PUT, create_file},
		{"/api/v1/files/folder", HTTP_POST, make_folder},
		{"/api/v1/files/move", HTTP_POST, move},
		{"/api/v1/images", HTTP_GET, images},
		{"/api/v1/images", HTTP_POST, create_image},
		{"/api/v1/images/active", HTTP_POST, select_image},
	};
	return service_register_routes(routes, sizeof(routes) / sizeof(routes[0]));
}
