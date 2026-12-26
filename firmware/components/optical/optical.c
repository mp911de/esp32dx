#include "optical.h"

#include <stdatomic.h>
#include <string.h>

#include "cdda.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "optical-usb.h"

enum {
	SECTOR = 2048,
	AHEAD = 16,
	AUDIO_SECTOR = 2352,
	LEAD_OUT = 0xAA,
	DATA_TRACK = 4,
	POLL_MS = 1000,
	AUDIO_MS = 10,
	GUEST_WAIT_MS = 3000,
	READ_LIMIT_MS = 5000,
	TYPE_OPTICAL = 5,
	PROFILE_DVD = 0x10,
	NO_DISC = 0x023A,
	BECOMING_READY = 0x0204,
	DISC_CHANGED = 0x0628,
	DRIVE_RESET = 0x0629
};

static struct {
	uint32_t generation;
	unsigned unlock_generation;
	uint8_t cdb[12];
	uint8_t length;
	unsigned size;
	int result;
} request;
EXT_RAM_BSS_ATTR static uint8_t sector_data[OPTICAL_BUFFER];
static struct {
	uint32_t generation;
	uint32_t sector;
	uint32_t count;
	uint32_t next;
	uint32_t damaged;
} read_ahead = {.damaged = UINT32_MAX - AHEAD};
static struct {
	uint32_t sector;
	uint32_t count;
	TickType_t since;
} reading;
static atomic_bool locked;
static atomic_uint unlock_generation;
static int failure;

static const char* const TAG = "optical";
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static OpticalMedia media;
static char name[32];
static uint8_t mounted;
static atomic_bool eject;
static void (*on_eject)(void);
static atomic_bool pending;
enum { FREE, READING, ABANDONED };
static atomic_int state;
static StaticSemaphore_t completion;
static SemaphoreHandle_t finished;

uint8_t optical_address(void) {
	portENTER_CRITICAL(&lock);
	const uint8_t address = mounted;
	portEXIT_CRITICAL(&lock);
	return address;
}

bool optical_name(char target[32]) {
	portENTER_CRITICAL(&lock);
	memcpy(target, name, sizeof(name));
	const bool present = mounted != 0;
	portEXIT_CRITICAL(&lock);
	return present;
}

uint32_t optical_generation(void) {
	portENTER_CRITICAL(&lock);
	const uint32_t generation = media.generation;
	portEXIT_CRITICAL(&lock);
	return generation;
}

void optical_media(OpticalMedia* target) {
	portENTER_CRITICAL(&lock);
	*target = media;
	portEXIT_CRITICAL(&lock);
}

void optical_on_eject(void (*callback)(void)) { on_eject = callback; }

static void show_eject(void) {
	if (on_eject) {
		on_eject();
	}
}

int optical_locked(void) { return atomic_load(&locked); }

void optical_retry_unlock(void) {
	atomic_fetch_add(&unlock_generation, 1);
	optical_wake();
}

bool optical_eject(void) {
	portENTER_CRITICAL(&lock);
	const bool present = mounted != 0 && !atomic_load(&locked);
	if (present) {
		atomic_store(&eject, true);
	}
	portEXIT_CRITICAL(&lock);
	if (present) {
		show_eject();
		optical_wake();
	}
	return present;
}

static void clear_disc(void) {
	if (media.blocks) {
		portENTER_CRITICAL(&lock);
		media = (OpticalMedia){.generation = media.generation + 1};
		portEXIT_CRITICAL(&lock);
		cdda_stop();
	}
}

static uint32_t be16(const uint8_t* data) {
	return ((uint32_t)data[0] << 8) | data[1];
}

static uint32_t be32(const uint8_t* data) {
	return (be16(data) << 16) | be16(data + 2);
}

static bool command(const uint8_t* cdb, uint8_t length, uint32_t bytes) {
	static const uint8_t sense[6] = {0x03, [4] = 18};
	const OpticalResult result = optical_command(cdb, length, bytes);
	failure = -0x040800;
	if (result == OPTICAL_OK) {
		return true;
	}
	if (result != OPTICAL_CHECK ||
		optical_command(sense, sizeof(sense), 18) != OPTICAL_OK) {
		return false;
	}
	const unsigned n = optical_received();
	if (n < 4) {
		return false;
	}
	const unsigned format = optical_buffer[0] & 127;
	unsigned key = 0, asc = 0, ascq = 0;
	if (format == 0x72 || format == 0x73) {
		key = optical_buffer[1] & 15;
		asc = optical_buffer[2];
		ascq = optical_buffer[3];
	} else if ((format == 0x70 || format == 0x71) && n >= 14 &&
			   optical_buffer[7] >= 6) {
		key = optical_buffer[2] & 15;
		asc = optical_buffer[12];
		ascq = optical_buffer[13];
	} else {
		return false;
	}
	const unsigned error = key * 256 + asc;
	if (key) {
		failure = -(int)(error * 256 + ascq);
	}
	if (error == NO_DISC || error == BECOMING_READY || error == DISC_CHANGED ||
		error == DRIVE_RESET) {
		clear_disc();
	} else {
		ESP_LOGW(TAG, "command %02X sense %04X/%02X", cdb[0], error, ascq);
	}
	return false;
}

static bool exact(const uint8_t* cdb, uint8_t length, uint32_t bytes) {
	return command(cdb, length, bytes) && optical_received() == bytes;
}

static bool tracks(OpticalMedia* next) {
	uint8_t toc[10] = {0x43, [8] = 4};
	if (!exact(toc, sizeof(toc), 4)) {
		return false;
	}
	const uint32_t size = be16(optical_buffer) + 2;
	if (size < 20 || size > 804 || (size - 4) % 8) {
		return false;
	}
	toc[7] = (uint8_t)(size >> 8);
	toc[8] = (uint8_t)size;
	if (!exact(toc, sizeof(toc), size) || be16(optical_buffer) + 2 != size) {
		return false;
	}
	const unsigned count = (size - 4) / 8 - 1;
	for (unsigned i = 0; i <= count; i++) {
		const uint8_t* entry = optical_buffer + 4 + i * 8;
		const uint32_t lba = be32(entry + 4);
		if ((i && lba <= next->tracks[i - 1].lba) ||
			entry[2] != (i == count ? LEAD_OUT : optical_buffer[2] + i)) {
			return false;
		}
		next->tracks[i] = (OpticalTrack){
			.lba = lba, .control = entry[1] & 15U, .number = entry[2]};
	}
	next->count = (uint8_t)count;
	next->blocks = next->tracks[count].lba;
	return true;
}

static void poll_disc(void) {
	static const uint8_t ready[6] = {0};
	static const uint8_t configuration[10] = {0x46, 2, [8] = 8};
	static const uint8_t capacity[10] = {0x25};
	if (!command(ready, sizeof(ready), 0) || media.blocks) {
		return;
	}
	OpticalMedia next = {.generation = media.generation + 1};
	if (exact(configuration, sizeof(configuration), 8)) {
		next.profile = be16(optical_buffer + 6);
	} else if (failure != -0x052000 && failure != -0x052400) {
		return;
	}
	const bool dvd = (next.profile >= PROFILE_DVD && next.profile <= 0x16) ||
					 next.profile == 0x1a || next.profile == 0x1b ||
					 next.profile == 0x2a || next.profile == 0x2b;
	if (!dvd && next.profile > 0x0a) {
		return;
	}
	if (dvd) {
		if (!exact(capacity, sizeof(capacity), 8) ||
			be32(optical_buffer + 4) != SECTOR ||
			be32(optical_buffer) == UINT32_MAX) {
			return;
		}
		next.blocks = be32(optical_buffer) + 1;
		next.count = 1;
		next.tracks[0] = (OpticalTrack){.number = 1, .control = DATA_TRACK};
		next.tracks[1] = (OpticalTrack){
			.number = LEAD_OUT, .control = DATA_TRACK, .lba = next.blocks};
	} else if (!tracks(&next)) {
		return;
	}
	if (!optical_connected()) {
		return;
	}
	portENTER_CRITICAL(&lock);
	media = next;
	portEXIT_CRITICAL(&lock);
	ESP_LOGI(TAG, "%u tracks, %lu blocks", next.count,
			 (unsigned long)next.blocks);
}

static bool read_audio(uint32_t sector, unsigned count) {
	const uint8_t cdb[12] = {0xbe,        4,      sector >> 24, sector >> 16,
							 sector >> 8, sector, [8] = count,  [9] = 0x10};
	return count <= OPTICAL_BUFFER / AUDIO_SECTOR &&
		   exact(cdb, sizeof(cdb), count * AUDIO_SECTOR) && optical_connected();
}

static int queue_command(uint32_t generation, const uint8_t* cdb,
						 uint8_t length, unsigned size) {
	read_ahead.count = 0;
	if (size > sizeof(sector_data) || length > sizeof(request.cdb)) {
		return -0x052400;
	}
	if (atomic_load(&state) != FREE) {
		if (!xSemaphoreTake(finished, 0)) {
			return -0x020401;
		}
		atomic_store(&state, FREE);
	}
	portENTER_CRITICAL(&lock);
	const bool queued = mounted && generation == media.generation;
	if (queued) {
		request.generation = generation;
		request.unlock_generation = atomic_load(&unlock_generation);
		memcpy(request.cdb, cdb, length);
		request.length = length;
		request.size = size;
		atomic_store(&pending, true);
	}
	portEXIT_CRITICAL(&lock);
	if (!queued) {
		return -0x023a00;
	}
	optical_wake();
	return 0;
}

int optical_query(uint32_t generation, const uint8_t* cdb, uint8_t length,
				  uint8_t* data, unsigned size) {
	const int refused = queue_command(generation, cdb, length, size);
	if (refused) {
		return refused;
	}
	const unsigned timeout =
		cdb[0] == 0x1b || cdb[0] == 0x2f ? OPTICAL_TIMEOUT_MS : GUEST_WAIT_MS;
	if (!xSemaphoreTake(finished, pdMS_TO_TICKS(timeout))) {
		atomic_store(&state, ABANDONED);
		return -0x040800;
	}
	if (request.result > 0 && data != NULL) {
		memcpy(data, sector_data, request.result);
	}
	return request.result;
}

static int read_blocks(uint32_t generation, uint32_t sector, uint32_t count) {
	const uint8_t cdb[10] = {0x28,        0,      sector >> 24, sector >> 16,
							 sector >> 8, sector, [8] = count};
	const int refused =
		queue_command(generation, cdb, sizeof(cdb), count * SECTOR);
	if (refused) {
		return refused;
	}
	atomic_store(&state, READING);
	reading.sector = sector;
	reading.count = count;
	return OPTICAL_LATER;
}

int optical_read(uint32_t generation, uint32_t sector, uint8_t* data,
				 uint32_t count) {
	if (count != 1) {
		return -0x052400;
	}
	portENTER_CRITICAL(&lock);
	const uint32_t blocks =
		mounted && generation == media.generation ? media.blocks : 0;
	portEXIT_CRITICAL(&lock);
	const bool follows = read_ahead.next == sector;
	read_ahead.next = sector + 1;
	if (blocks && read_ahead.generation == generation &&
		sector - read_ahead.sector < read_ahead.count) {
		memcpy(data, sector_data + (sector - read_ahead.sector) * SECTOR,
			   SECTOR);
		return 0;
	}
	if (atomic_load(&state) == READING && reading.sector == sector &&
		request.generation == generation) {
		if (!xSemaphoreTake(finished, 0)) {
			if (xTaskGetTickCount() - reading.since <
				pdMS_TO_TICKS(READ_LIMIT_MS)) {
				return OPTICAL_LATER;
			}
			atomic_store(&state, ABANDONED);
			if (reading.count > 1) {
				read_ahead.damaged = sector;
			}
			return -0x040800;
		}
		atomic_store(&state, FREE);
		if (request.result == (int)(reading.count * SECTOR)) {
			read_ahead.generation = generation;
			read_ahead.sector = sector;
			read_ahead.count = reading.count;
			memcpy(data, sector_data, SECTOR);
			return 0;
		}
		if (reading.count == 1) {
			return request.result < 0 ? request.result : -0x031100;
		}
		read_ahead.damaged = sector;
		return read_blocks(generation, sector, 1);
	}
	const bool ahead =
		follows && sector < blocks && sector - read_ahead.damaged >= AHEAD;
	const uint32_t left = blocks - sector;
	reading.since = xTaskGetTickCount();
	return read_blocks(generation, sector,
					   !ahead         ? 1
					   : left < AHEAD ? left
									  : AHEAD);
}

static int unload_disc(bool immediate) {
	const uint8_t unload[6] = {0x1b, immediate, [4] = 2};
	if (atomic_load(&locked)) {
		return media.blocks ? -0x055302 : -0x025302;
	}
	if (!command(unload, sizeof(unload), 0)) {
		return failure;
	}
	clear_disc();
	return 0;
}

static void service_guest(unsigned* handled_unlock) {
	if (!atomic_load(&pending)) {
		return;
	}
	request.result = -0x023a00;
	if (optical_connected() && request.generation == media.generation &&
		atomic_load(&state) != ABANDONED) {
		const uint8_t* cdb = request.cdb;
		if (cdb[0] == 0x1b && (cdb[4] & 3) == 2) {
			if (!atomic_load(&locked)) {
				show_eject();
			}
			request.result = unload_disc(cdb[1] & 1);
		} else if (!command(cdb, request.length, request.size)) {
			request.result = failure;
		} else if (optical_connected()) {
			if (cdb[0] == 0x1e && !(cdb[4] & 2)) {
				atomic_store(&locked, (cdb[4] & 1) != 0);
				*handled_unlock = request.unlock_generation;
			}
			request.result = (int)optical_received();
			if (request.result > 0) {
				memcpy(sector_data, optical_buffer, request.result);
			}
		}
	}
	atomic_store(&pending, false);
	xSemaphoreGive(finished);
}

static size_t copy_text(char* target, const uint8_t* source, size_t size) {
	while (size && (source[size - 1] == ' ' || !source[size - 1])) {
		size--;
	}
	for (size_t i = 0; i < size; i++) {
		const uint8_t c = source[i];
		target[i] =
			c >= ' ' && c <= '~' && c != '"' && c != '\\' ? (char)c : '?';
	}
	target[size] = '\0';
	return size;
}

void optical_run(uint8_t address, bool apple) {
	static const uint8_t inquiry[6] = {0x12, [4] = 36};
	static const uint8_t wake[7] = {0xEA, [6] = 1};
	for (unsigned attempt = 0; !exact(inquiry, sizeof(inquiry), 36);
		 attempt++) {
		if (attempt == 2 || !optical_connected()) {
			return;
		}
	}
	if ((optical_buffer[0] & 31U) != TYPE_OPTICAL) {
		return;
	}
	char label[32] = {0};
	const size_t vendor = copy_text(label, optical_buffer + 8, 8);
	label[vendor] = ' ';
	copy_text(label + vendor + 1, optical_buffer + 16, 16);
	if (apple && !command(wake, sizeof(wake), 0)) {
		if ((-failure >> 16) == 6) {
			(void)command(wake, sizeof(wake), 0);
		}
		if (!optical_connected()) {
			return;
		}
	}
	if (!finished) {
		finished = xSemaphoreCreateBinaryStatic(&completion);
	}
	atomic_store(&eject, false);
	atomic_store(&locked, false);
	unsigned handled_unlock = atomic_load(&unlock_generation);
	portENTER_CRITICAL(&lock);
	mounted = address;
	memcpy(name, label, sizeof(name));
	portEXIT_CRITICAL(&lock);
	ESP_LOGI(TAG, "%s connected", label);
	TickType_t last = xTaskGetTickCount() - pdMS_TO_TICKS(POLL_MS);
	TickType_t last_unlock = last;
	while (optical_connected()) {
		const unsigned requested = atomic_load(&unlock_generation);
		if (requested != handled_unlock) {
			const TickType_t now = xTaskGetTickCount();
			if (!atomic_load(&locked)) {
				handled_unlock = requested;
			} else if (now - last_unlock >= pdMS_TO_TICKS(POLL_MS)) {
				const uint8_t allow[6] = {0x1e};
				last_unlock = now;
				if (command(allow, sizeof(allow), 0)) {
					atomic_store(&locked, false);
					handled_unlock = requested;
				}
			}
		}
		if (atomic_exchange(&eject, false)) {
			(void)unload_disc(false);
		}
		service_guest(&handled_unlock);
		uint32_t lba = 0;
		unsigned count = 0;
		if (cdda_request(media.generation, &lba, &count)) {
			cdda_submit(read_audio(lba, count) ? optical_buffer : NULL);
			continue;
		}
		if (atomic_load(&pending) || atomic_load(&eject)) {
			continue;
		}
		if (cdda_position(&lba) == 0x11) {
			(void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(AUDIO_MS));
			continue;
		}
		const TickType_t elapsed = xTaskGetTickCount() - last;
		if (elapsed >= pdMS_TO_TICKS(POLL_MS)) {
			poll_disc();
			last = xTaskGetTickCount();
		} else {
			(void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS) - elapsed);
		}
	}
	portENTER_CRITICAL(&lock);
	mounted = 0;
	atomic_store(&locked, false);
	name[0] = '\0';
	portEXIT_CRITICAL(&lock);
	clear_disc();
	service_guest(&handled_unlock);
}
