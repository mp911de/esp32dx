#include "boot-media.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "service.h"
#include "storage-io.h"
#include "storage.h"

#define DECIMAL_GB 1000000000ULL
#define DECIMAL_MB 1000000ULL

static StorageCard last_card = STORAGE_CARD_READY;

static bool stored(const char* media_root, char* resolved, const char* path) {
	if (strchr(path, '\\') != NULL) {
		return false;
	}
	for (const char* segment = path; segment != NULL;
		 segment = strchr(segment, '/')) {
		segment += *segment == '/';
		if (strncmp(segment, "..", 2) == 0 &&
			(segment[2] == '/' || segment[2] == '\0')) {
			return false;
		}
	}
	const int length = snprintf(resolved, GUEST_PATH, "%s%s%s", media_root,
								path[0] == '/' ? "" : "/", path);
	return length > 0 && length < GUEST_PATH;
}

const char* guest_relative_media(const char* media_root, const char* path) {
	size_t length = strlen(media_root);
	while (length > 0 && media_root[length - 1] == '/') {
		length--;
	}
	if (strncmp(path, media_root, length) != 0 || path[length] != '/') {
		return "";
	}
	const char* relative = path + length;
	while (relative[1] == '/') {
		relative++;
	}
	return relative;
}

void guest_record_cdrom(const char* media_root, const char* path) {
	const char* relative = guest_relative_media(media_root, path);
	if (path[0] != '\0' && strncmp(relative, "/discs/", 7) != 0) {
		return;
	}
	char record[GUEST_PATH];
	char folder[GUEST_PATH];
	if (!stored(media_root, record, "/discs/.inserted") ||
		!stored(media_root, folder, "/discs")) {
		return;
	}
	(void)mkdir(folder, 0775);
	FILE* file = fopen(record, "w");
	const size_t length = strlen(relative);
	bool recorded = file != NULL &&
					fwrite(relative, 1, length, file) == length &&
					fwrite("\n", 1, 1, file) == 1;
	if (file != NULL) {
		recorded = fclose(file) == 0 && recorded;
	}
	if (!recorded) {
		service_console_printf("CD-ROM drive choice could not be recorded.");
	}
}

bool guest_image_path(const char* media_root, char* resolved,
					  const char* name) {
	char path[GUEST_PATH];
	return name[0] != '\0' &&
		   snprintf(path, sizeof(path), "/images/%s", name) <
			   (int)sizeof(path) &&
		   stored(media_root, resolved, path);
}

bool guest_active_image(const char* media_root, char* disk) {
	char name[PREBOOT_NAME];
	(void)storage_active(name, sizeof(name));
	struct stat details;
	if (!guest_image_path(media_root, disk, name)) {
		return false;
	}
	if (stat(disk, &details) != 0 || !S_ISREG(details.st_mode)) {
		service_console_printf(
			"Disk image %s is unavailable. The Guest has no hard disk.", name);
		return false;
	}
	return true;
}

bool guest_image_named(const char* name) {
	const size_t length = strlen(name);
	return length > 4 && length < PREBOOT_NAME &&
		   strcmp(name + length - 4, ".img") == 0 && name[0] != '.' &&
		   strspn(name,
				  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz01234567"
				  "89._-") == length;
}

static void list_image(PrebootSetup* truth, const char* name, uint64_t bytes,
					   const char* keep) {
	truth->images_total++;
	const bool kept = strcmp(name, keep) == 0;
	int at = truth->images_count;
	while (at > 0 && strcmp(name, truth->images[at - 1].name) < 0) {
		at--;
	}
	int count = truth->images_count;
	if (count == PREBOOT_IMAGES) {
		int drop = PREBOOT_IMAGES - 1;
		if (strcmp(truth->images[drop].name, keep) == 0) {
			drop--;
		}
		if (at > drop && !kept) {
			return;
		}
		memmove(&truth->images[drop], &truth->images[drop + 1],
				(size_t)(count - drop - 1) * sizeof(truth->images[0]));
		count--;
		at = at > drop ? at - 1 : at;
	}
	memmove(&truth->images[at + 1], &truth->images[at],
			(size_t)(count - at) * sizeof(truth->images[0]));
	(void)snprintf(truth->images[at].name, PREBOOT_NAME, "%s", name);
	truth->images[at].megabytes = (uint32_t)(bytes / (1024ULL * 1024ULL));
	truth->images_count = count + 1;
}

static void list_images(const char* media_root, PrebootSetup* truth) {
	char folder[GUEST_PATH];
	storage_lock();
	DIR* directory =
		stored(media_root, folder, "/images") ? opendir(folder) : NULL;
	const struct dirent* item = NULL;
	while (directory != NULL && (item = readdir(directory)) != NULL) {
		char path[GUEST_PATH];
		struct stat details;
		if (guest_image_named(item->d_name) &&
			guest_image_path(media_root, path, item->d_name) &&
			stat(path, &details) == 0 && S_ISREG(details.st_mode)) {
			list_image(truth, item->d_name, (uint64_t)details.st_size,
					   truth->active);
		}
	}
	if (directory != NULL) {
		(void)closedir(directory);
	}
	storage_unlock();
}

void guest_choose_image(const char* media_root, PrebootSetup* truth) {
	(void)storage_active(truth->active, sizeof(truth->active));
	list_images(media_root, truth);
	truth->no_disk_entry = true;
	bool present = truth->active[0] == '\0';
	for (int index = 0; index < truth->images_count; index++) {
		present |= strcmp(truth->images[index].name, truth->active) == 0;
	}
	if (truth->images_count == 0) {
		(void)snprintf(truth->sentence, sizeof(truth->sentence),
					   "There is no Disk image. The Guest starts without a "
					   "hard disk.");
	} else if (!present) {
		(void)snprintf(truth->sentence, sizeof(truth->sentence),
					   "Disk image %.24s is gone. The Guest starts without a "
					   "hard disk.",
					   truth->active);
	}
}

static StorageCard read_card(uint64_t* total, uint64_t* free_bytes) {
	StorageCard card = storage_card(total, free_bytes);
	if (card == STORAGE_CARD_UNREADABLE && last_card == STORAGE_CARD_ABSENT &&
		storage_retry() == 0) {
		card = storage_card(total, free_bytes);
	}
	last_card = card;
	return card;
}

void guest_describe_card(PrebootSetup* truth, char* text, size_t capacity) {
	uint64_t total = 0;
	uint64_t free_bytes = 0;
	const StorageCard card = read_card(&total, &free_bytes);
	const unsigned long long total_gb = (total + DECIMAL_GB / 2) / DECIMAL_GB;
	if (card == STORAGE_CARD_ABSENT) {
		(void)snprintf(text, capacity, "No SD Card");
		truth->blocked = true;
		(void)snprintf(truth->sentence, sizeof(truth->sentence),
					   "Insert an SD card.");
	} else if (card == STORAGE_CARD_UNREADABLE) {
		(void)snprintf(text, capacity, "SD Card unreadable");
		truth->blocked = true;
		(void)snprintf(truth->sentence, sizeof(truth->sentence),
					   "The SD card cannot be read. Format it as FAT and "
					   "restart the Device.");
	} else if (free_bytes >= DECIMAL_GB) {
		(void)snprintf(text, capacity, "SD Card (%llu GB): %llu GB free",
					   total_gb, (unsigned long long)(free_bytes / DECIMAL_GB));
	} else {
		(void)snprintf(text, capacity, "SD Card (%llu GB): %llu MB free",
					   total_gb, (unsigned long long)(free_bytes / DECIMAL_MB));
	}
}

const char* guest_recorded_disc(const char* media_root, char* inserted) {
	char record[GUEST_PATH];
	if (!stored(media_root, record, "/discs/.inserted")) {
		return NULL;
	}
	FILE* file = fopen(record, "r");
	if (file == NULL) {
		return NULL;
	}
	char path[GUEST_PATH + 1];
	const size_t length = fread(path, 1, sizeof(path) - 1, file);
	const bool read_ok = !ferror(file);
	(void)fclose(file);
	if (length == 0) {
		return NULL;
	}
	path[length] = '\0';
	path[strcspn(path, "\r\n")] = '\0';
	bool found = false;
	if (read_ok && length < GUEST_PATH) {
		if (path[0] == '\0') {
			return NULL;
		}
		struct stat details;
		found = strncmp(path, "/discs/", 7) == 0 &&
				stored(media_root, inserted, path) &&
				stat(inserted, &details) == 0 &&
				(S_ISREG(details.st_mode) || S_ISDIR(details.st_mode));
	}
	if (!found) {
		inserted[0] = '\0';
		service_console_printf(
			"Recorded CD-ROM disc %s is unavailable. The drive is empty.",
			path);
		return NULL;
	}
	return inserted;
}
