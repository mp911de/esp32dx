#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "esp_attr.h"
#include "esp_rom_crc.h"
#include "fat-volume.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"
#include "psram.h"
#include "storage.h"
#include "task-stacks.h"
#ifndef CONFIG_IDF_TARGET_LINUX
#include "network-time.h"
#endif

enum {
	SLOTS = SERVICE_TRANSFERS + SERVICE_REFUSALS,
	BLOCK = SERVICE_TRANSFER_BLOCK,
	PART = SERVICE_UPLOAD_PART,
	SMALL_BODY = 4096,
	IDLE_SECONDS = 5,
	STEP_SECONDS = 6,
	DRAIN_SECONDS = 2,
	CLAIM_SECONDS = 1,
	STALE_SECONDS = 600,
	SWEEP_SECONDS = 60,
	CLOCK_SLACK_SECONDS = 60,
	WAIT_MS = 20,
	WORK_MS = 10,
	ID_DIGITS = 16,
	ID = 20,
	NUMBER = 24,
	SENTENCE = 256,
	REPLY = 768,
	SCRAP = 2048,
	FOLDER_MODE = 0775,
	FILE_MODE = 0664,
	YEAR_2020 = 1577836800,
};

static const char BAD_REQUEST[] = "400 Bad Request";
static const char NOT_FOUND[] = "404 Not Found";
static const char CONFLICT[] = "409 Conflict";
static const char FULL[] = "507 Insufficient Storage";
static const char FAILED[] = "500 Internal Server Error";
static const char BUSY[] = "429 Too Many Requests";
static const char OK[] = "200 OK";
static const char IN_USE[] = "In use by the Guest.";
static const char EXISTS[] = "This path exists already.";
static const char NO_FOLDER[] =
	"The file cannot be created. Its folder must exist.";
static const char UNCHANGED[] =
	"The upload did not complete. The file is unchanged.";
static const char NO_IMAGE[] = "No Disk image has this path.";
static const char TWO_RUNNING[] =
	"Two transfers are running. Try again in 2 seconds.";
static const char SAME_FILE[] =
	"This file is being transferred. Try again in 2 seconds.";
static const char UPLOADS[] = "/temp/http/uploads";

typedef enum { FREE, BEGIN, RECEIVE, COMMIT, SEND, ANSWER, DRAIN, DONE } State;

typedef struct {
	atomic_int state;
	httpd_req_t* request;
	char* buffer;
	const char* refusal;
	size_t fill;
	size_t sent;
	size_t unread;
	long long left;
	long long offset;
	long long total;
	long long position;
	TickType_t progress;
	TickType_t step;
	int seconds;
	uint32_t crc;
	uint32_t expected;
	int file;
	StorageReader* reader;
	const char* memory;
	diskview* view;
	diskview_file entry;
	bool upload;
	bool create;
	bool part;
	bool keep;
	bool closing;
	char id[ID];
	char name[DISKVIEW_NAME];
	char* target;
	char* inside;
	char reply[REPLY];
} Slot;

EXT_RAM_BSS_ATTR static Slot slots[SLOTS];
EXT_RAM_BSS_ATTR static char targets[SERVICE_TRANSFERS][SERVICE_PATH];
EXT_RAM_BSS_ATTR static char insides[SERVICE_TRANSFERS][SERVICE_QUERY];
static TaskHandle_t worker;
static bool copying;
static TickType_t swept;

static void run_slots(const Slot* except);

bool service_transfer_task(void) {
	return worker != NULL && xTaskGetCurrentTaskHandle() == worker;
}

static void enter(Slot* slot, State state, int seconds) {
	slot->progress = xTaskGetTickCount();
	slot->step = slot->progress;
	slot->seconds = seconds;
	atomic_store(&slot->state, state);
}

static bool late(const Slot* slot) {
	const TickType_t now = xTaskGetTickCount();
	return now - slot->progress > pdMS_TO_TICKS(slot->seconds * 1000) ||
		   now - slot->step > pdMS_TO_TICKS(STEP_SECONDS * 1000);
}

static void compose(Slot* slot, const char* status, const char* type,
					const char* body) {
	slot->closing = slot->closing || slot->unread > PART;
	slot->keep = !slot->closing;
	slot->sent = 0;
	slot->fill = (size_t)snprintf(
		slot->reply, sizeof(slot->reply),
		"HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
		"Cache-Control: no-store\r\n%s%s\r\n%s",
		status, type, strlen(body), status == BUSY ? "Retry-After: 2\r\n" : "",
		slot->closing ? "Connection: close\r\n" : "", body);
	enter(slot, ANSWER, DRAIN_SECONDS);
}

static void answer(Slot* slot, const char* status, const char* sentence) {
	compose(slot, status, "text/plain", sentence);
}

static void report(Slot* slot, const char* status, long long offset,
				   bool complete) {
	char name[DISKVIEW_NAME * 2];
	char json[SENTENCE];
	service_json_escape(name, sizeof(name), slot->name);
	(void)snprintf(json, sizeof(json),
				   "{\"ok\":%s,\"offset\":%lld,\"size\":%lld,"
				   "\"complete\":%s,\"name\":\"%s\"}",
				   status == OK ? "true" : "false", offset, slot->total,
				   complete ? "true" : "false", name);
	compose(slot, status, "application/json", json);
}

static long long bytes_of(const struct stat* details) {
	return sizeof(details->st_size) == sizeof(uint32_t)
			   ? (long long)(uint32_t)details->st_size
			   : (long long)details->st_size;
}

static void upload_path(const char* name, char* path, size_t capacity) {
	(void)snprintf(path, capacity, "%s%s%s%s", service_config->storage_root,
				   UPLOADS, name[0] != '\0' ? "/" : "", name);
}

static void part_path(const Slot* slot, char* path) {
	char name[ID + 8];
	(void)snprintf(name, sizeof(name), "%s.part", slot->id);
	upload_path(name, path, SERVICE_PATH);
}

static void drop_part(const Slot* slot) {
	char path[SERVICE_PATH];
	part_path(slot, path);
	(void)unlink(path);
}

static void release(Slot* slot) {
	slot->memory = NULL;
	if (slot->view != NULL) {
		diskview_close(slot->view);
		slot->view = NULL;
	}
	if (slot->reader != NULL) {
		storage_reader_close(slot->reader);
		slot->reader = NULL;
	}
	if (slot->file >= 0) {
		(void)close(slot->file);
		slot->file = -1;
	}
}

static void finish(Slot* slot, bool keep) {
	release(slot);
	slot->keep = keep;
	atomic_store(&slot->state, DONE);
}

static bool taken(const Slot* slot) {
	for (const Slot* other = slots; other < slots + SERVICE_TRANSFERS;
		 other++) {
		const int state = atomic_load(&other->state);
		if (other != slot && state >= RECEIVE && state <= SEND &&
			(other->upload || slot->upload) &&
			storage_same_path(other->target, slot->target)) {
			return true;
		}
	}
	return false;
}

static bool number(const Slot* slot, const char* key, int base,
				   long long* value) {
	char text[NUMBER];
	char* end = text;
	if (!service_query_text(slot->request, key, text, sizeof(text))) {
		return false;
	}
	*value = strtoll(text, &end, base);
	return end != text && *end == '\0' && *value >= 0;
}

static int read_reader(void* context, uint64_t offset, void* data,
					   size_t length) {
	size_t done = 0;
	while (done < length) {
		const ssize_t count = storage_reader_read(
			context, (off_t)(offset + done), (char*)data + done, length - done);
		if (count <= 0) {
			return -1;
		}
		done += (size_t)count;
		vTaskDelay(1);
	}
	return 0;
}

static bool write_all(int file, const char* data, size_t length) {
	while (length > 0) {
		const ssize_t count = write(file, data, length);
		if (count <= 0) {
			return false;
		}
		data += count;
		length -= (size_t)count;
		vTaskDelay(1);
	}
	return true;
}

static int image_read(void* context, uint64_t offset, void* data,
					  size_t length) {
	const int file = *(const int*)context;
	return lseek(file, (off_t)offset, SEEK_SET) == (off_t)offset &&
				   read(file, data, length) == (ssize_t)length
			   ? 0
			   : -1;
}

static int image_write(void* context, uint64_t offset, const void* data,
					   size_t length) {
	const int file = *(const int*)context;
	return lseek(file, (off_t)offset, SEEK_SET) == (off_t)offset &&
				   write(file, data, length) == (ssize_t)length
			   ? 0
			   : -1;
}

static bool open_reader(Slot* slot, struct stat* details) {
	slot->reader = storage_reader_open(slot->target);
	if (slot->reader != NULL &&
		storage_reader_stat(slot->reader, details) == 0 &&
		S_ISREG(details->st_mode)) {
		return true;
	}
	release(slot);
	return false;
}

static const char* inside(const Slot* slot) {
	return slot->inside + strspn(slot->inside, "/");
}

static bool open_inside(Slot* slot, const struct stat* details, char* sentence,
						size_t capacity) {
	slot->view = diskview_open(read_reader, NULL, slot->reader,
							   (uint64_t)bytes_of(details), sentence, capacity);
	return slot->view != NULL;
}

static bool may_write_inside(Slot* slot) {
	struct stat details;
	long long replace = 0;
	char sentence[SENTENCE];
	(void)number(slot, "replace", 10, &replace);
	if (!open_reader(slot, &details)) {
		answer(slot, NOT_FOUND, NO_IMAGE);
		return false;
	}
	const bool opened = open_inside(slot, &details, sentence, sizeof(sentence));
	const bool present = opened && replace != 1 &&
						 diskview_find(slot->view, inside(slot), &slot->entry,
									   sentence, sizeof(sentence)) == 0;
	release(slot);
	if (present) {
		const char* name = strrchr(slot->inside, '/');
		(void)snprintf(sentence, sizeof(sentence), "%.200s exists already.",
					   name != NULL ? name + 1 : slot->inside);
	}
	if (!opened || present) {
		answer(slot, CONFLICT, sentence);
		return false;
	}
	return true;
}

static bool folder_present(const Slot* slot) {
	char folder[SERVICE_PATH];
	struct stat details;
	(void)snprintf(folder, sizeof(folder), "%.*s",
				   (int)(strrchr(slot->target, '/') - slot->target),
				   slot->target);
	return stat(folder, &details) == 0 && S_ISDIR(details.st_mode);
}

static bool writable(const char* path) {
	StorageHold* hold = storage_reserve(path);
	if (hold == NULL) {
		return false;
	}
	storage_release(hold);
	const int file = open(path, O_RDWR);
	if (file >= 0) {
		(void)close(file);
	}
	return file >= 0 || errno != EBUSY;
}

static bool claim(Slot* slot) {
	if (writable(slot->target)) {
		return true;
	}
	if (errno != EBUSY) {
		answer(slot, NOT_FOUND, NO_FOLDER);
	} else if (late(slot)) {
		answer(slot, CONFLICT, IN_USE);
	}
	return false;
}

static int open_part(const char* path) {
	const int flags = O_RDWR | O_CREAT | O_APPEND;
	const int file = open(path, flags, FILE_MODE);
	if (file >= 0 || errno != ENOENT) {
		return file;
	}
	char folder[SERVICE_PATH];
	upload_path("", folder, sizeof(folder));
	char* const start = folder + strlen(service_config->storage_root) + 1;
	for (char* slash = strchr(start, '/'); slash != NULL;
		 slash = strchr(slash + 1, '/')) {
		*slash = '\0';
		(void)mkdir(folder, FOLDER_MODE);
		*slash = '/';
	}
	(void)mkdir(folder, FOLDER_MODE);
	return open(path, flags, FILE_MODE);
}

static bool open_upload(Slot* slot, long long stored) {
	char path[SERVICE_PATH];
	struct stat details;
	part_path(slot, path);
	slot->file = open_part(path);
	if (slot->file >= 0 && fstat(slot->file, &details) == 0 &&
		(bytes_of(&details) == stored ||
		 ftruncate(slot->file, (off_t)stored) == 0)) {
		return true;
	}
	release(slot);
	(void)unlink(path);
	return false;
}

static bool parse_part(Slot* slot) {
	long long crc = 0;
	char offset[2];
	slot->part =
		service_query_text(slot->request, "id", slot->id, sizeof(slot->id)) ||
		service_query_text(slot->request, "offset", offset, sizeof(offset));
	if (!slot->part) {
		static unsigned counter;
		slot->offset = 0;
		slot->total = (long long)slot->unread;
		(void)snprintf(slot->id, sizeof(slot->id), "plain%u", ++counter);
		return true;
	}
	if (strspn(slot->id, "0123456789abcdef") != ID_DIGITS ||
		slot->id[ID_DIGITS] != '\0' ||
		!number(slot, "offset", 10, &slot->offset) ||
		!number(slot, "total", 10, &slot->total) ||
		(slot->unread > 0 && !number(slot, "crc", 16, &crc))) {
		answer(slot, BAD_REQUEST,
			   "Give id with 16 hex digits, offset, total and crc.");
		return false;
	}
	slot->expected = (uint32_t)crc;
	return true;
}

static long long stored_bytes(const Slot* slot) {
	char path[SERVICE_PATH];
	struct stat details;
	part_path(slot, path);
	if (!slot->part || slot->total == 0 || stat(path, &details) != 0) {
		return 0;
	}
	const long long whole = bytes_of(&details) / PART * PART;
	const long long last = (slot->total - 1) / PART * PART;
	return whole < last ? whole : last;
}

static void begin_upload(Slot* slot) {
	const long long length = (long long)slot->unread;
	struct stat details;
	uint64_t card = 0;
	uint64_t unused = 0;
	if (httpd_req_get_hdr_value_len(slot->request, "Transfer-Encoding") > 0) {
		slot->closing = true;
		answer(slot, "411 Length Required", "Send a Content-Length.");
		return;
	}
	if (!parse_part(slot)) {
		return;
	}
	if (slot->total > UINT32_MAX || (slot->part && length > PART)) {
		answer(slot, "413 Content Too Large",
			   "A file holds at most 4 GB, a part at most 256 KiB.");
		return;
	}
	if (taken(slot)) {
		if (late(slot)) {
			answer(slot, BUSY, SAME_FILE);
		}
		return;
	}
	if (slot->inside[0] == '\0' && !folder_present(slot)) {
		answer(slot, NOT_FOUND, NO_FOLDER);
		return;
	}
	if (!claim(slot)) {
		return;
	}
	if (slot->inside[0] != '\0') {
		if (slot->offset == 0 && !may_write_inside(slot)) {
			return;
		}
	} else if (stat(slot->target, &details) == 0) {
		if (slot->create || S_ISDIR(details.st_mode)) {
			answer(slot, CONFLICT,
				   slot->create
					   ? EXISTS
					   : "A folder has this path. Upload to a file name "
						 "inside it.");
			return;
		}
	}
	const long long stored = stored_bytes(slot);
	if (slot->part && length == 0 && slot->total > 0) {
		report(slot, OK, stored, false);
		return;
	}
	if (slot->offset != stored) {
		report(slot, CONFLICT, stored, false);
		return;
	}
	if (slot->part && slot->offset + length != slot->total && length != PART) {
		answer(slot, BAD_REQUEST,
			   "Every part but the last holds 262144 bytes.");
		return;
	}
	(void)storage_card(&card, &unused);
	if ((uint64_t)(slot->total - stored) > unused) {
		answer(slot, FULL, "The SD card has too little free space.");
		return;
	}
	if (!open_upload(slot, stored)) {
		answer(slot, FAILED, UNCHANGED);
		return;
	}
	slot->fill = 0;
	slot->crc = 0;
	slot->position = 0;
	slot->left = length;
	enter(slot, RECEIVE, IDLE_SECONDS);
}

static bool parse_range(Slot* slot, const char* tag, long long* from,
						long long* to) {
	char text[NUMBER * 3];
	char condition[NUMBER * 2];
	*from = 0;
	*to = slot->total - 1;
	if (httpd_req_get_hdr_value_str(slot->request, "Range", text,
									sizeof(text)) != ESP_OK ||
		strncmp(text, "bytes=", 6) != 0 ||
		(httpd_req_get_hdr_value_len(slot->request, "If-Range") > 0 &&
		 (httpd_req_get_hdr_value_str(slot->request, "If-Range", condition,
									  sizeof(condition)) != ESP_OK ||
		  strcmp(condition, tag) != 0))) {
		return false;
	}
	char* end = text;
	const long long first = strtoll(text + 6, &end, 10);
	if (end == text + 6 || *end != '-' || first < 0) {
		return false;
	}
	const char* last = end + 1;
	const long long until = strtoll(last, &end, 10);
	if (*end != '\0' || (end != last && until < first)) {
		return false;
	}
	*from = first;
	*to = end != last && until < *to ? until : *to;
	return true;
}

static void send_headers(Slot* slot, const char* path, const char* tag) {
	long long from = 0;
	long long to = 0;
	const bool partial = parse_range(slot, tag, &from, &to);
	if (partial && from >= slot->total) {
		release(slot);
		answer(slot, "416 Range Not Satisfiable",
			   "The range starts behind the end.");
		return;
	}
	slot->position = from;
	slot->left = to - from + 1;
	slot->sent = 0;
	size_t used = service_json_append(
		slot->buffer, BLOCK, 0,
		"HTTP/1.1 %s\r\nContent-Type: application/octet-stream\r\n"
		"Content-Length: %lld\r\nAccept-Ranges: bytes\r\n"
		"Content-Disposition: ",
		partial ? "206 Partial Content" : OK, slot->left);
	service_disposition(path, slot->buffer + used, BLOCK - used);
	used += strlen(slot->buffer + used);
	if (tag[0] != '\0') {
		used =
			service_json_append(slot->buffer, BLOCK, used, "\r\nETag: %s", tag);
	}
	if (partial) {
		used = service_json_append(slot->buffer, BLOCK, used,
								   "\r\nContent-Range: bytes %lld-%lld/%lld",
								   from, to, slot->total);
	}
	slot->fill = service_json_append(slot->buffer, BLOCK, used, "\r\n\r\n");
	enter(slot, SEND, IDLE_SECONDS);
}

static void begin_crash_dump(Slot* slot) {
	if (service_config->crash_dump == NULL) {
		answer(slot, NOT_FOUND, "No crash dump is stored.");
		return;
	}
	slot->target[0] = '\0';
	slot->memory = service_config->crash_dump;
	slot->total = (long long)service_config->crash_dump_size;
	send_headers(slot, "crash-dump.bin", "");
}

static void begin_download(Slot* slot) {
	struct stat details;
	char sentence[SENTENCE];
	if (taken(slot)) {
		if (late(slot)) {
			answer(slot, BUSY, SAME_FILE);
		}
		return;
	}
	const bool within = slot->inside[0] != '\0';
	const bool changing = storage_writing(slot->target);
	if (!within && changing) {
		answer(slot, "423 Locked", IN_USE);
		return;
	}
	if (!open_reader(slot, &details)) {
		answer(slot, NOT_FOUND, within ? NO_IMAGE : "No file has this path.");
		return;
	}
	slot->total = bytes_of(&details);
	if (within) {
		const bool opened =
			open_inside(slot, &details, sentence, sizeof(sentence));
		if (!opened || diskview_find(slot->view, inside(slot), &slot->entry,
									 sentence, sizeof(sentence)) != 0) {
			release(slot);
			answer(slot, opened ? NOT_FOUND : CONFLICT, sentence);
			return;
		}
		slot->total = slot->entry.size;
	}
	char tag[NUMBER * 2] = "";
	if (!changing) {
		(void)snprintf(tag, sizeof(tag), "\"%llx-%llx\"", slot->total,
					   (long long)details.st_mtime);
	}
	send_headers(slot, within ? slot->inside : slot->target, tag);
}

static void begin(Slot* slot) {
	const char* uri = slot->request->uri;
	const bool within = strncmp(uri, "/api/v1/image/", 14) == 0;
	slot->closing = false;
	slot->id[0] = '\0';
	slot->name[0] = '\0';
	slot->total = 0;
	slot->upload = slot->request->method == HTTP_PUT;
	slot->create = strncmp(uri, "/api/v1/files/create", 20) == 0;
	slot->unread = slot->upload ? slot->request->content_len : 0;
	if (slot->refusal != NULL) {
		answer(slot, BUSY, slot->refusal);
		return;
	}
	slot->inside[0] = '\0';
	if (strncmp(uri, "/api/v1/crash-dump", 18) == 0) {
		begin_crash_dump(slot);
		return;
	}
	if (!storage_available()) {
		answer(slot, "503 Service Unavailable", storage_status());
		return;
	}
	EXT_RAM_BSS_ATTR static char path[SERVICE_QUERY];
	if (!service_storage_target(slot->request, within ? "image" : "path", path,
								slot->target) ||
		path[strspn(path, "/")] == '\0' ||
		(within && (!service_query_text(slot->request, "path", slot->inside,
										SERVICE_QUERY) ||
					inside(slot)[0] == '\0'))) {
		answer(slot, BAD_REQUEST,
			   within ? "Give image=/images/NAME.img and the path inside it, "
						"percent-encoded."
					  : "Give a public storage path as path=/folder/name, "
						"percent-encoded.");
		return;
	}
	slot->upload ? begin_upload(slot) : begin_download(slot);
}

static int copy_source(void* context, void* data, size_t capacity,
					   size_t* got) {
	Slot* slot = context;
	if (slot->fill == slot->sent) {
		run_slots(slot);
		const ssize_t count = read(slot->file, slot->buffer, BLOCK);
		if (count < 0) {
			return -1;
		}
		slot->fill = (size_t)count;
		slot->sent = 0;
	}
	const size_t rest = slot->fill - slot->sent;
	*got = rest < capacity ? rest : capacity;
	memcpy(data, slot->buffer + slot->sent, *got);
	slot->sent += *got;
	return 0;
}

static bool copy_into_image(Slot* slot, int image, char* sentence,
							size_t capacity) {
	struct stat details;
	long long replace = 0;
	(void)number(slot, "replace", 10, &replace);
	(void)snprintf(sentence, capacity, "%s", UNCHANGED);
	diskview* view =
		fstat(image, &details) == 0 && lseek(slot->file, 0, SEEK_SET) == 0
			? diskview_open(image_read, image_write, &image,
							(uint64_t)bytes_of(&details), sentence, capacity)
			: NULL;
	if (view == NULL) {
		return false;
	}
	slot->fill = 0;
	slot->sent = 0;
	copying = true;
	const int result = diskview_write(
		view, inside(slot), service_wall_time(slot->request), replace == 1,
		copy_source, slot, slot->name, sentence, capacity);
	copying = false;
	diskview_close(view);
	return result == 0;
}

static void commit_inside(Slot* slot) {
	char sentence[SENTENCE];
	const int image = open(slot->target, O_RDWR);
	if (image < 0) {
		if (errno == EBUSY && !late(slot)) {
			return;
		}
		const bool used = errno == EBUSY;
		release(slot);
		answer(slot, used ? CONFLICT : NOT_FOUND, used ? IN_USE : NO_IMAGE);
		return;
	}
	const bool stored =
		copy_into_image(slot, image, sentence, sizeof(sentence));
	const bool closed = close(image) == 0;
	release(slot);
	drop_part(slot);
	if (!stored || !closed) {
		answer(
			slot, stored ? FAILED : CONFLICT,
			stored ? "The Disk image could not be written in full." : sentence);
		return;
	}
	report(slot, OK, slot->total, true);
}

static void commit_file(Slot* slot) {
	char part[SERVICE_PATH];
	part_path(slot, part);
	if (slot->file >= 0) {
		const int file = slot->file;
		slot->file = -1;
		if (close(file) != 0) {
			(void)unlink(part);
			answer(slot, FAILED, UNCHANGED);
			return;
		}
	}
	const int result = service_commit_upload(part, slot->target, slot->create);
	if (result == EBUSY && !late(slot)) {
		return;
	}
	if (result == 0) {
		report(slot, OK, slot->total, true);
		return;
	}
	(void)unlink(part);
	if (result == EBUSY || result == EEXIST) {
		answer(slot, CONFLICT, result == EBUSY ? IN_USE : EXISTS);
		return;
	}
	answer(slot, FAILED,
		   result == SERVICE_RESTORE_FAILED
			   ? "The upload failed and the original file could not be "
				 "restored."
			   : UNCHANGED);
}

static bool commit(Slot* slot) {
	if (slot->inside[0] == '\0') {
		commit_file(slot);
	} else if (copying) {
		enter(slot, COMMIT, CLAIM_SECONDS);
	} else {
		commit_inside(slot);
	}
	return atomic_load(&slot->state) != COMMIT;
}

static void cut_back(Slot* slot) {
	if (slot->part) {
		(void)ftruncate(slot->file, (off_t)slot->offset);
	}
	release(slot);
	if (!slot->part) {
		drop_part(slot);
	}
}

static void store_block(Slot* slot) {
	slot->crc =
		esp_rom_crc32_le(slot->crc, (const uint8_t*)slot->buffer, slot->fill);
	slot->position += (long long)slot->fill;
	if (!write_all(slot->file, slot->buffer, slot->fill) ||
		(!slot->part && slot->position % PART == 0 && fsync(slot->file) != 0)) {
		const bool full = errno == ENOSPC;
		cut_back(slot);
		answer(
			slot, full ? FULL : FAILED,
			full ? "The SD card is full. The file is unchanged." : UNCHANGED);
		return;
	}
	slot->fill = 0;
	slot->progress = xTaskGetTickCount();
	slot->step = slot->progress;
	if (slot->left > 0) {
		return;
	}
	const long long end = slot->offset + (long long)slot->request->content_len;
	if (slot->part && slot->crc != slot->expected) {
		cut_back(slot);
		answer(slot, "422 Unprocessable Content",
			   "The part arrived damaged. Send it again.");
	} else if (end < slot->total) {
		release(slot);
		report(slot, OK, end, false);
	} else {
		enter(slot, COMMIT, CLAIM_SECONDS);
	}
}

static bool receive(Slot* slot) {
	bool moved = false;
	while (slot->left > 0 && slot->fill < BLOCK) {
		const size_t room = BLOCK - slot->fill;
		const int count = httpd_req_recv(
			slot->request, slot->buffer + slot->fill,
			slot->left < (long long)room ? (size_t)slot->left : room);
		if (count == HTTPD_SOCK_ERR_TIMEOUT) {
			break;
		}
		if (count <= 0) {
			cut_back(slot);
			finish(slot, false);
			return true;
		}
		slot->fill += (size_t)count;
		slot->left -= count;
		slot->unread -= (size_t)count;
		slot->progress = xTaskGetTickCount();
		moved = true;
	}
	if (slot->fill == BLOCK || slot->left == 0) {
		store_block(slot);
		return true;
	}
	if (late(slot)) {
		cut_back(slot);
		slot->closing = true;
		answer(slot, "408 Request Timeout",
			   "The upload stalled. The file is unchanged.");
	}
	return moved;
}

static bool push(Slot* slot, const char* data) {
	const int count =
		httpd_send(slot->request, data + slot->sent, slot->fill - slot->sent);
	if (count > 0) {
		slot->sent += (size_t)count;
		slot->progress = xTaskGetTickCount();
		return true;
	}
	if (count != HTTPD_SOCK_ERR_TIMEOUT || late(slot)) {
		finish(slot, false);
	}
	return false;
}

static bool next_block(Slot* slot) {
	char sentence[SENTENCE];
	const size_t length = slot->left < BLOCK ? (size_t)slot->left : BLOCK;
	const uint64_t offset = (uint64_t)slot->position;
	int result = 0;
	if (slot->memory != NULL) {
		memcpy(slot->buffer, slot->memory + offset, length);
	} else if (slot->view != NULL) {
		result =
			diskview_file_read(slot->view, &slot->entry, offset, slot->buffer,
							   length, sentence, sizeof(sentence));
	} else {
		result = read_reader(slot->reader, offset, slot->buffer, length);
	}
	if (result != 0) {
		return false;
	}
	slot->sent = 0;
	slot->fill = length;
	slot->position += (long long)length;
	slot->left -= (long long)length;
	slot->progress = xTaskGetTickCount();
	slot->step = slot->progress;
	return true;
}

static bool send_file(Slot* slot) {
	if (slot->sent == slot->fill && (slot->left == 0 || !next_block(slot))) {
		finish(slot, slot->left == 0);
		return true;
	}
	return push(slot, slot->buffer);
}

static bool send_answer(Slot* slot) {
	if (!push(slot, slot->reply)) {
		return atomic_load(&slot->state) == DONE;
	}
	if (slot->sent == slot->fill) {
		if (slot->closing) {
			(void)shutdown(httpd_req_to_sockfd(slot->request), SHUT_WR);
		}
		enter(slot, slot->unread > 0 ? DRAIN : DONE, DRAIN_SECONDS);
	}
	return true;
}

static bool drain(Slot* slot) {
	char scrap[SCRAP];
	size_t total = 0;
	while (slot->unread > 0 && total < BLOCK) {
		const int count = httpd_req_recv(
			slot->request, scrap,
			slot->unread < sizeof(scrap) ? slot->unread : sizeof(scrap));
		if (count == HTTPD_SOCK_ERR_TIMEOUT && !late(slot)) {
			return total > 0;
		}
		if (count <= 0) {
			finish(slot, false);
			return true;
		}
		slot->unread -= (size_t)count;
		total += (size_t)count;
	}
	if (slot->unread == 0 || late(slot)) {
		finish(slot, slot->keep && slot->unread == 0);
	}
	return true;
}

static void complete(Slot* slot) {
	if (!slot->keep) {
		(void)shutdown(httpd_req_to_sockfd(slot->request), SHUT_RDWR);
	}
	(void)httpd_req_async_handler_complete(slot->request);
	slot->request = NULL;
	atomic_store(&slot->state, FREE);
}

static bool turn(Slot* slot) {
	switch ((State)atomic_load(&slot->state)) {
		case BEGIN:
			begin(slot);
			return atomic_load(&slot->state) != BEGIN;
		case RECEIVE:
			return receive(slot);
		case COMMIT:
			return commit(slot);
		case SEND:
			return send_file(slot);
		case ANSWER:
			return send_answer(slot);
		case DRAIN:
			return drain(slot);
		default:
			return false;
	}
}

static void wait_for_sockets(void) {
	fd_set incoming;
	fd_set outgoing;
	FD_ZERO(&incoming);
	FD_ZERO(&outgoing);
	int highest = -1;
	for (const Slot* slot = slots; slot < slots + SLOTS; slot++) {
		const int state = atomic_load(&slot->state);
		const bool reads = state == RECEIVE || state == DRAIN;
		if (reads || state == SEND || state == ANSWER) {
			const int socket = httpd_req_to_sockfd(slot->request);
			FD_SET(socket, reads ? &incoming : &outgoing);
			highest = socket > highest ? socket : highest;
		}
	}
	if (highest < 0) {
		vTaskDelay(pdMS_TO_TICKS(WAIT_MS));
		return;
	}
	struct timeval limit = {.tv_usec = WAIT_MS * 1000};
	(void)select(highest + 1, &incoming, &outgoing, NULL, &limit);
}

static bool running(void) {
	for (const Slot* slot = slots; slot < slots + SLOTS; slot++) {
		if (atomic_load(&slot->state) != FREE) {
			return true;
		}
	}
	return false;
}

static bool clock_set(void) {
#ifdef CONFIG_IDF_TARGET_LINUX
	return true;
#else
	return network_time_last_sync() != 0;
#endif
}

static bool in_use(const char* name) {
	for (const Slot* slot = slots; slot < slots + SERVICE_TRANSFERS; slot++) {
		const size_t length = strlen(slot->id);
		if (atomic_load(&slot->state) != FREE && length > 0 &&
			strncasecmp(name, slot->id, length) == 0) {
			return true;
		}
	}
	return false;
}

static void sweep(void) {
	const TickType_t now_ticks = xTaskGetTickCount();
	if (!clock_set() ||
		(swept != 0 &&
		 now_ticks - swept < pdMS_TO_TICKS(SWEEP_SECONDS * 1000))) {
		return;
	}
	swept = now_ticks | 1;
	char path[SERVICE_PATH];
	upload_path("", path, sizeof(path));
	DIR* folder = opendir(path);
	if (folder == NULL) {
		return;
	}
	const time_t now = time(NULL);
	const struct dirent* item = NULL;
	while ((item = readdir(folder)) != NULL) {
		struct stat details;
		upload_path(item->d_name, path, sizeof(path));
		if (in_use(item->d_name) || stat(path, &details) != 0 ||
			!S_ISREG(details.st_mode)) {
			continue;
		}
		if (details.st_mtime < YEAR_2020 ||
			details.st_mtime > now + CLOCK_SLACK_SECONDS) {
			(void)utime(path, NULL);
		} else if (now - details.st_mtime > STALE_SECONDS) {
			(void)unlink(path);
		}
		vTaskDelay(1);
	}
	(void)closedir(folder);
}

static void give_way(void) {
	static TickType_t rested;
	if (xTaskGetTickCount() - rested < pdMS_TO_TICKS(WORK_MS)) {
		taskYIELD();
		return;
	}
	vTaskDelay(1);
	rested = xTaskGetTickCount();
}

static void run_slots(const Slot* except) {
	bool moved = false;
	for (Slot* slot = slots; slot < slots + SLOTS; slot++) {
		moved = (slot != except && turn(slot)) || moved;
		if (atomic_load(&slot->state) == DONE) {
			complete(slot);
		}
	}
	if (!moved && except == NULL) {
		wait_for_sockets();
	}
	give_way();
	sweep();
}

static void work(void* unused) {
	(void)unused;
	for (;;) {
		if (running()) {
			run_slots(NULL);
		} else {
			sweep();
			(void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(SWEEP_SECONDS * 1000));
		}
	}
}

static esp_err_t body_done(httpd_req_t* request) {
	return request->content_len <= SMALL_BODY &&
				   httpd_req_get_hdr_value_len(request, "Transfer-Encoding") ==
					   0
			   ? ESP_OK
			   : ESP_FAIL;
}

static esp_err_t refuse(httpd_req_t* request, const char* status,
						const char* sentence) {
	httpd_resp_set_hdr(request, "Retry-After", "2");
	(void)httpd_resp_send_custom_err(request, status, sentence);
	return body_done(request);
}

esp_err_t service_transfer(httpd_req_t* request) {
	Slot* found = NULL;
	for (Slot* slot = slots; slot < slots + SLOTS && found == NULL; slot++) {
		found = atomic_load(&slot->state) == FREE ? slot : NULL;
	}
	const bool refused = found == NULL || found >= slots + SERVICE_TRANSFERS;
	if (found == NULL || (refused && request->content_len <= SMALL_BODY)) {
		return refuse(request, BUSY, TWO_RUNNING);
	}
	if (worker == NULL ||
		httpd_req_async_handler_begin(request, &found->request) != ESP_OK) {
		return refuse(request, "503 Service Unavailable",
					  "No memory for a transfer.");
	}
	found->refusal = refused ? TWO_RUNNING : NULL;
	enter(found, BEGIN, CLAIM_SECONDS);
	xTaskNotifyGive(worker);
	return ESP_OK;
}

static bool start_worker(char* stack) {
#ifdef CONFIG_IDF_TARGET_LINUX
	(void)stack;
	return xTaskCreate(work, "transfer", STACK_SERVICE_TRANSFER, NULL,
					   PRIORITY_SERVICE_JOBS, &worker) == pdPASS;
#else
	static StaticTask_t control;
	worker = xTaskCreateStaticPinnedToCore(
		work, "transfer", STACK_SERVICE_TRANSFER, NULL, PRIORITY_SERVICE_JOBS,
		(StackType_t*)stack, &control, CORE_DEVICES);
	return worker != NULL;
#endif
}

esp_err_t service_transfer_start(void) {
	for (Slot* slot = slots; slot < slots + SLOTS; slot++) {
		slot->file = -1;
	}
	char* memory = psram_take(PSRAM_TRANSFER,
							  SERVICE_TRANSFER_BYTES + STACK_SERVICE_TRANSFER);
	if (memory == NULL) {
		return ESP_ERR_NO_MEM;
	}
	memory += -(uintptr_t)memory % SERVICE_TRANSFER_ALIGN;
	for (int index = 0; index < SERVICE_TRANSFERS; index++) {
		slots[index].buffer = memory + index * BLOCK;
		slots[index].target = targets[index];
		slots[index].inside = insides[index];
	}
	return start_worker(memory + SERVICE_TRANSFERS * BLOCK) ? ESP_OK
															: ESP_ERR_NO_MEM;
}
