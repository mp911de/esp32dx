#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "internal.h"

enum {
	PATH = SERVICE_PATH,
	QUERY = SERVICE_QUERY,
	NAME = 256,
	IMAGE_NAME = 64,
	IMAGE_MB_MAX = 2047,
	FOLDER_MODE = 0775,
	FILE_MODE = 0664,
};

static const char* const BAD_REQUEST = "400 Bad Request";
static const char* const NOT_FOUND = "404 Not Found";
static const char* const CONFLICT = "409 Conflict";
static const char* const EXISTS = "412 Precondition Failed";
static const char* const CREATED = "201 Created";
static const char OK_JSON[] = "{\"ok\":true}";
static const char ROUTE[] = "/api/v1/files";
static const char* const FAILED = "500 Internal Server Error";
static const char* const IMAGES = "/images";
static const char* const DISCS = "/discs";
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

static bool resolve(const char* path, size_t length, char* resolved) {
	while (length > 0 && *path == '/') {
		path++;
		length--;
	}
	while (length > 0 && path[length - 1] == '/') {
		length--;
	}
	const int written =
		snprintf(resolved, PATH, "%s%s%.*s", service_config->storage_root,
				 length > 0 ? "/" : "", (int)length, path);
	return written > 0 && written < PATH - (int)strlen(KEPT) &&
		   storage_public_path(resolved);
}

bool service_storage_target(httpd_req_t* request, const char* key, char* path,
							char* resolved) {
	return storage_available() &&
		   service_query_text(request, key, path, QUERY) &&
		   resolve(path, strlen(path), resolved);
}

static bool decode_url(const char* url, char* path) {
	const char* host = url[0] != '/' ? strstr(url, "://") : NULL;
	const char* in = host != NULL ? strchr(host + 3, '/') : url;
	const size_t route = sizeof(ROUTE) - 1;
	if (in == NULL || strncmp(in, ROUTE, route) != 0) {
		return false;
	}
	in += route;
	const size_t length = strcspn(in, "?#");
	return (length == 0 || in[0] == '/') &&
		   service_decode_path(in, length, path, QUERY);
}

static const char* path_in_image(const char* path, char* resolved) {
	const char* slash = strchr(path + strspn(path, "/"), '/');
	for (; slash != NULL; slash = strchr(slash + 1, '/')) {
		struct stat details;
		if (slash - path > 4 && strncasecmp(slash - 4, ".img", 4) == 0 &&
			resolve(path, (size_t)(slash - path), resolved) &&
			stat(resolved, &details) == 0 && S_ISREG(details.st_mode)) {
			return slash + strspn(slash, "/");
		}
	}
	return NULL;
}

static bool locate(const char* url, char* path, char* resolved,
				   const char** inside) {
	*inside = NULL;
	if (!storage_available() || !decode_url(url, path)) {
		return false;
	}
	*inside = path_in_image(path, resolved);
	if (*inside == NULL) {
		return resolve(path, strlen(path), resolved);
	}
	for (char* end = path + strlen(path); end > *inside && end[-1] == '/';) {
		*--end = '\0';
	}
	return true;
}

bool service_storage_locate(httpd_req_t* request, char* path, char* resolved,
							const char** inside) {
	return locate(request->uri, path, resolved, inside);
}

static bool is_root(const char* resolved) {
	return strcmp(resolved, service_config->storage_root) == 0;
}

esp_err_t service_storage_bad_path(httpd_req_t* request) {
	if (!storage_available()) {
		return service_reply_error(request, "503 Service Unavailable",
								   storage_status());
	}
	return service_reply_error(
		request, BAD_REQUEST,
		"Give a public storage path like /folder/name, percent-encoded.");
}

bool service_list_begin(httpd_req_t* request) {
	static const char head[] =
		"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
		"Cache-Control: no-store\r\nTransfer-Encoding: chunked\r\n\r\n";
	if (request->method == HTTP_HEAD) {
		return httpd_send(request, head, sizeof(head) - 1) ==
			   (int)sizeof(head) - 1;
	}
	httpd_resp_set_type(request, "application/json");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	return true;
}

bool service_list_text(httpd_req_t* request, const char* text) {
	return text[0] == '\0' ||
		   httpd_resp_send_chunk(request, text, HTTPD_RESP_USE_STRLEN) ==
			   ESP_OK;
}

esp_err_t service_list_end(httpd_req_t* request) {
	return httpd_resp_send_chunk(request, NULL, 0);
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
			sent = service_list_text(request, escaped);
			used = 0;
		}
	}
	escaped[used] = '\0';
	return sent && (used == 0 || service_list_text(request, escaped));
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
	if (!service_list_text(request, first ? "{\"name\":\"" : ",{\"name\":\"") ||
		!send_escaped(request, name)) {
		return VISIT_FAILED;
	}
	if (S_ISDIR(details->st_mode)) {
		return sent_or_failed(
			service_list_text(request, "\",\"type\":\"folder\"}"));
	}
	(void)snprintf(numbers, sizeof(numbers),
				   "\",\"type\":\"file\",\"size\":%lld,\"modified\":%lld}",
				   (long long)details->st_size, (long long)details->st_mtime);
	return sent_or_failed(service_list_text(request, numbers));
}

static esp_err_t list(httpd_req_t* request, const char* path,
					  const char* resolved) {
	bool sent = service_list_begin(request);
	if (request->method == HTTP_HEAD) {
		return sent ? ESP_OK : ESP_FAIL;
	}
	sent = sent && service_list_text(request, "{\"path\":\"") &&
		   send_escaped(request, path[0] == '\0' ? "/" : path) &&
		   service_list_text(request, "\",\"entries\":[");
	const bool found = each_entry(request, resolved, send_entry, &sent);
	uint64_t total = 0;
	uint64_t unused = 0;
	(void)storage_card(&total, &unused);
	char card[80];
	(void)snprintf(card, sizeof(card), "],\"total\":%llu,\"free\":%llu}",
				   (unsigned long long)total, (unsigned long long)unused);
	return found && sent && service_list_text(request, card)
			   ? service_list_end(request)
			   : ESP_FAIL;
}

static esp_err_t get(httpd_req_t* request) {
	char path[QUERY];
	char resolved[PATH];
	const char* inside = NULL;
	struct stat details;
	if (!service_storage_locate(request, path, resolved, &inside)) {
		return service_storage_bad_path(request);
	}
	if (service_query_has(request, "path")) {
		return service_reply_error(request, BAD_REQUEST, SERVICE_OLD_QUERY);
	}
	if (inside != NULL) {
		return inside[0] != '\0' && service_image_file(resolved, inside)
				   ? service_transfer(request)
				   : service_image_list(request, resolved, inside);
	}
	return is_root(resolved) ||
				   (stat(resolved, &details) == 0 && S_ISDIR(details.st_mode))
			   ? list(request, path, resolved)
			   : service_transfer(request);
}

static bool locate_entry(httpd_req_t* request, char* path, char* resolved,
						 const char** inside) {
	return service_storage_locate(request, path, resolved, inside) &&
		   (*inside != NULL ? (*inside)[0] != '\0' : !is_root(resolved));
}

void service_disposition(const char* path, char* header, size_t capacity) {
	const char* name = strrchr(path, '/');
	name = name != NULL ? name + 1 : path;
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

static void kept_path(char* path, const char* resolved) {
	const int prefix = (int)(strrchr(resolved, '/') + 1 - resolved);
	(void)snprintf(path, PATH, "%.*s%s", prefix, resolved, KEPT);
}

static int publish(const char* part, const char* resolved, bool create_only) {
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
	kept_path(kept, resolved);
	int reason = rename(part, resolved) == 0 ? 0 : errno;
	if (reason == EEXIST && !create_only) {
		if (rename(resolved, kept) != 0) {
			reason = errno;
		} else if (rename(part, resolved) != 0) {
			reason = errno;
			if (rename(kept, resolved) != 0) {
				reason = SERVICE_RESTORE_FAILED;
			}
		} else {
			reason = 0;
			(void)unlink(kept);
		}
	}
	return reason;
}

int service_commit_upload(const char* part, const char* resolved,
						  bool create_only) {
	storage_lock();
	const int result = publish(part, resolved, create_only);
	storage_unlock();
	return result;
}

static esp_err_t make_folder(httpd_req_t* request) {
	char path[QUERY];
	char resolved[PATH];
	const char* inside = NULL;
	if (!locate_entry(request, path, resolved, &inside)) {
		return service_storage_bad_path(request);
	}
	if (inside != NULL) {
		return service_image_make_folder(request, resolved, inside);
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
	httpd_resp_set_status(request, CREATED);
	return service_reply_json(request, OK_JSON);
}

static bool public_child(const char* folder, const char* name) {
	char child[PATH + NAME + 1];
	(void)snprintf(child, sizeof(child), "%s/%s", folder, name);
	return storage_public_path(child);
}

static bool would_expose(const char* from, const char* to) {
	char held[PATH + NAME + 1];
	struct stat details;
	(void)snprintf(held, sizeof(held), "%s/http", from);
	return !public_child(from, "http") && stat(held, &details) == 0 &&
		   public_child(to, "http");
}

static esp_err_t move_on_card(httpd_req_t* request, const char* from,
							  const char* to) {
	struct stat details;
	const bool private = would_expose(from, to);
	storage_lock();
	const bool missing = stat(from, &details) != 0;
	const bool taken = stat(to, &details) == 0;
	const bool moved = !missing && !taken && !private && rename(from, to) == 0;
	const int reason = errno;
	storage_unlock();
	if (missing) {
		return httpd_resp_send_custom_err(request, NOT_FOUND,
										  "Nothing has this path.");
	}
	if (taken) {
		return httpd_resp_send_custom_err(
			request, EXISTS,
			"The new path exists already. Nothing is overwritten.");
	}
	if (private) {
		return httpd_resp_send_custom_err(
			request, CONFLICT,
			"This folder holds private files of the Device. It cannot be "
			"moved.");
	}
	if (!moved) {
		return failed(
			request, reason, NOT_FOUND,
			"The move failed. The folder of the new path must exist.");
	}
	return service_reply_json(request, OK_JSON);
}

static esp_err_t move(httpd_req_t* request) {
	char path[QUERY];
	char target[QUERY];
	char from[PATH];
	char to[PATH];
	const char* inside = NULL;
	const char* renamed = NULL;
	const char* destination = service_header(request, "Destination");
	if (!locate_entry(request, path, from, &inside)) {
		return service_storage_bad_path(request);
	}
	if (destination == NULL || !locate(destination, target, to, &renamed) ||
		(renamed != NULL ? renamed[0] == '\0' : is_root(to))) {
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST,
			"Give Destination: /api/v1/files/NEW/PATH, percent-encoded.");
	}
	if (inside == NULL && renamed == NULL) {
		return move_on_card(request, from, to);
	}
	if (inside == NULL || renamed == NULL || !storage_same_path(from, to)) {
		return httpd_resp_send_custom_err(
			request, BAD_REQUEST, "A rename keeps the file in its folder.");
	}
	return service_image_move(request, from, inside, renamed);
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
	const char* inside = NULL;
	struct stat details;
	if (!locate_entry(request, path, resolved, &inside)) {
		return service_storage_bad_path(request);
	}
	if (inside != NULL) {
		return service_image_delete(request, resolved, inside);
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
	return removed ? service_reply_json(request, OK_JSON)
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
	return sent_or_failed(service_list_text(request, item));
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
	bool sent = service_list_begin(request) &&
				service_list_text(request, "{\"active\":\"") &&
				service_list_text(request, active) &&
				service_list_text(request, "\",\"images\":[");
	const bool found = each_entry(request, resolved, send_image, &sent);
	return found && sent && service_list_text(request, "]}")
			   ? service_list_end(request)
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
	storage_lock();
	(void)close(file);
	storage_unlock();
	return service_create_image(request, resolved, megabytes);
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
	return recorded ? service_reply_json(request, OK_JSON)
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
		{"/api/v1/files/?*", HTTP_GET, get},
		{"/api/v1/files/?*", HTTP_HEAD, get},
		{"/api/v1/files/?*", HTTP_PUT, service_transfer},
		{"/api/v1/files/?*", HTTP_DELETE, delete},
		{"/api/v1/files/?*", HTTP_MKCOL, make_folder},
		{"/api/v1/files/?*", HTTP_MOVE, move},
		{"/api/v1/crash-dump", HTTP_GET, service_transfer},
		{"/api/v1/crash-dump", HTTP_HEAD, service_transfer},
		{"/api/v1/images", HTTP_GET, images},
		{"/api/v1/images", HTTP_POST, create_image},
		{"/api/v1/images/active", HTTP_POST, select_image},
	};
	const esp_err_t result = service_transfer_start();
	return result == ESP_OK ? service_register_routes(
								  routes, sizeof(routes) / sizeof(routes[0]))
							: result;
}
