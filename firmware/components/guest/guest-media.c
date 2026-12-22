#include "guest-media.h"

#include <stdio.h>
#include <string.h>

#include "boot-media.h"
#include "esp_random.h"
#include "floppy.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest-runtime.h"
#include "service.h"
#include "storage-io.h"
#include "storage.h"

enum { FLOPPY_DRAIN_MS = 1000, FLOPPY_SAVE_MS = 20000, FLOPPY_POLL_MS = 10 };

enum { FLOPPY, CDROM, DRIVES };

static SemaphoreHandle_t media_lock;
static char cd_request[GUEST_PATH];
static Floppy floppy;
static Floppy requested_floppy;
static char revision[MEDIA_REVISION];
static const char* floppy_error;
static bool floppy_deferred;
static TickType_t drain_started;
static bool pending[DRIVES];
static char cdrom_path[GUEST_PATH];

void guest_media_lock(void) { xSemaphoreTake(media_lock, portMAX_DELAY); }
void guest_media_unlock(void) { xSemaphoreGive(media_lock); }

static void new_revision(void) {
	(void)snprintf(revision, sizeof(revision), "%08x%08x",
				   (unsigned)esp_random(), (unsigned)esp_random());
}

bool guest_media_init(const GuestConfig* config) {
	memset(pending, 0, sizeof(pending));
	floppy_deferred = false;
	floppy = (Floppy){0};
	floppy_error = "";
	new_revision();
	if (config->floppy && config->floppy[0]) {
		(void)snprintf(floppy.source, sizeof(floppy.source), "%s",
					   config->floppy);
		(void)snprintf(floppy.backing, sizeof(floppy.backing), "%s",
					   config->floppy);
		floppy.read_write = true;
	}
	memset(cdrom_path, 0, sizeof(cdrom_path));
	media_lock = xSemaphoreCreateMutex();
	return media_lock != NULL;
}

void guest_media_discard(void) {
	if (media_lock) {
		vSemaphoreDelete(media_lock);
	}
	media_lock = NULL;
}

GuestMedia guest_media_locked(void) {
	return (GuestMedia){.cdrom = cdrom_path,
						.revision = revision,
						.pending = pending[FLOPPY],
						.read_write = floppy.read_write,
						.fork = floppy.fork,
						.source = floppy.source,
						.backing = floppy.backing,
						.error = floppy_error};
}

static void cdrom_ejected(void) {
	guest_media_lock();
	cdrom_path[0] = 0;
	guest.settings.hardware.cdrom = NULL;
	guest_media_unlock();
	guest_record_cdrom(guest.media_root, "");
}

void guest_media_prepare(const GuestConfig* config) {
	guest.settings.hardware.cdrom_ejected = cdrom_ejected;
	floppy_recover();
	guest.settings.hardware.floppy = config->floppy;
	const char* cdrom = config->cdrom;
	if (cdrom != NULL && cdrom[0] != '\0') {
		(void)snprintf(cdrom_path, GUEST_PATH, "%s", cdrom);
		cdrom = cdrom_path;
	} else if (cdrom == NULL) {
		cdrom = guest_recorded_disc(guest.media_root, cdrom_path);
	} else {
		cdrom = NULL;
	}
	if (cdrom != NULL) {
		guest.settings.hardware.cdrom = cdrom;
	}
}

void guest_media_started(const GuestConfig* config) {
	if (config->cdrom != NULL) {
		guest_record_cdrom(guest.media_root, cdrom_path);
	}
}

void guest_change_floppy(void) {
	bool busy = machine_floppy_busy(guest.machine);
	if (busy && !floppy_deferred) {
		drain_started = xTaskGetTickCount();
		floppy_deferred = true;
		return;
	}
	if (busy &&
		xTaskGetTickCount() - drain_started < pdMS_TO_TICKS(FLOPPY_DRAIN_MS)) {
		return;
	}
	floppy_deferred = false;
	static FloppyDetail detail;
	guest_media_lock();
	Floppy next = requested_floppy;
	guest_media_unlock();
	const char* error =
		busy ? "Drive A is still transferring data."
			 : floppy_change(guest.machine, &floppy, &next, &detail);
	if (error && !error[0]) {
		error = "Cannot change the floppy.";
	}
	guest_media_lock();
	if (!error) {
		floppy = next;
	}
	floppy_error = error ? error : "";
	pending[FLOPPY] = false;
	guest_media_unlock();
	service_console_printf(
		"Drive A: %s",
		error ? error : (next.source[0] ? next.backing : "empty"));
}

void guest_media_poll(void) {
	if (floppy_deferred) {
		guest_change_floppy();
	}
}

void guest_change_cdrom(void) {
	guest_media_lock();
	char path[GUEST_PATH];
	memcpy(path, cd_request, sizeof(path));
	guest_media_unlock();
	const char* file = path[0] ? path : NULL;
	int result = machine_cdrom(guest.machine, file);
	if (!result) {
		guest_record_cdrom(guest.media_root, path);
	}
	guest_media_lock();
	if (!result) {
		memcpy(cdrom_path, path, sizeof(cdrom_path));
		guest.settings.hardware.cdrom = file ? cdrom_path : NULL;
	}
	pending[CDROM] = false;
	guest_media_unlock();
	service_console_printf(
		result == 0 ? "CD-ROM drive: %s" : "CD-ROM drive: could not open %s",
		file ? file : "empty");
}

bool guest_request_floppy(const char* file, const char* expected,
						  bool read_write, bool fork, char* receipt) {
	if (file && (strlen(file) >= GUEST_PATH || !storage_public_path(file) ||
				 storage_same_path(file, guest.media_root))) {
		return false;
	}
	guest_media_lock();
	if (pending[FLOPPY] || (expected && strcmp(expected, revision))) {
		guest_media_unlock();
		return false;
	}
	bool same = false;
	if (file && !fork) {
		char backing[GUEST_PATH], observed[MEDIA_REVISION];
		memcpy(backing, floppy.backing, sizeof(backing));
		memcpy(observed, revision, sizeof(observed));
		guest_media_unlock();
		bool mounted = backing[0] && storage_same_path(file, backing);
		struct stat info;
		if (read_write && !mounted && stat(file, &info) == 0 &&
			S_ISDIR(info.st_mode)) {
			StorageHold* probe = storage_reserve(file);
			if (!probe) {
				return false;
			}
			storage_release(probe);
		}
		guest_media_lock();
		same = mounted && !floppy.snapshot[0];
		if (strcmp(observed, revision) ||
			(same && read_write != floppy.read_write)) {
			guest_media_unlock();
			return false;
		}
	}
	new_revision();
	if (receipt) {
		memcpy(receipt, revision, strlen(revision) + 1);
	}
	floppy_error = "";
	if (same) {
		(void)snprintf(floppy.source, sizeof(floppy.source), "%s", file);
		(void)snprintf(floppy.backing, sizeof(floppy.backing), "%s", file);
		floppy.fork = false;
		guest_media_unlock();
		return true;
	}
	requested_floppy = (Floppy){.read_write = read_write, .fork = fork};
	if (file) {
		(void)snprintf(requested_floppy.source, sizeof(requested_floppy.source),
					   "%s", file);
	}
	pending[FLOPPY] = true;
	guest_media_unlock();
	const Event event = {.kind = EVENT_FLOPPY};
	return xQueueSend(guest.events, &event, portMAX_DELAY) == pdTRUE;
}

const char* guest_save_floppy(void) {
	if (media_lock == NULL) {
		return NULL;
	}
	bool asked = false;
	for (unsigned waited = 0; waited < FLOPPY_SAVE_MS;
		 waited += FLOPPY_POLL_MS) {
		guest_media_lock();
		const bool saving = pending[FLOPPY];
		const bool unsaved = floppy.owner != NULL;
		const char* error = floppy_error;
		guest_media_unlock();
		if (!saving) {
			if (!unsaved) {
				return NULL;
			}
			if (asked) {
				return error[0] ? error : "The save failed.";
			}
			asked = guest_request_floppy(NULL, NULL, false, false, NULL);
		}
		vTaskDelay(pdMS_TO_TICKS(FLOPPY_POLL_MS));
	}
	return "The save takes too long.";
}

bool guest_request_cdrom(const char* file, const char* expected) {
	if (file && (strlen(file) >= GUEST_PATH || !storage_public_path(file))) {
		return false;
	}
	guest_media_lock();
	if (pending[CDROM] ||
		(expected &&
		 (expected[0] ? strcmp(expected, guest_relative_media(guest.media_root,
															  cdrom_path)) != 0
					  : cdrom_path[0] != 0))) {
		guest_media_unlock();
		return false;
	}
	pending[CDROM] = true;
	(void)snprintf(cd_request, sizeof(cd_request), "%s", file ? file : "");
	guest_media_unlock();
	const Event event = {.kind = EVENT_CDROM};
	return xQueueSend(guest.events, &event, portMAX_DELAY) == pdTRUE;
}
