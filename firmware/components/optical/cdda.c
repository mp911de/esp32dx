#include "cdda.h"

#include <string.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "optical.h"

enum {
	PLAYING = 0x11,
	PAUSED = 0x12,
	COMPLETE = 0x13,
	FAILED = 0x14,
	IDLE = 0x15,
	SECTOR_FRAMES = 588,
	BATCH = 8,
	BUFFER_FRAMES = 2 * BATCH * SECTOR_FRAMES,
	CHANNELS = 2
};

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
EXT_RAM_BSS_ATTR static int16_t samples[BUFFER_FRAMES][CHANNELS];
static struct {
	uint32_t generation;
	uint32_t start;
	uint32_t end;
	uint32_t next;
	uint32_t played;
	unsigned serial;
	uint8_t status;
	bool pausing;
} player = {.status = IDLE};

typedef struct {
	uint8_t select;
	uint8_t volume;
} Port;
static Port outputs[2] = {{1, 255}, {2, 255}};
static bool mixing;

void cdda_controls(const uint8_t* page) {
	if (!page) {
		cdda_stop();
	}
	portENTER_CRITICAL(&lock);
	for (unsigned i = 0; i < 2; i++) {
		outputs[i] = (Port){.select = page ? page[8 + 2 * i] : 1U << i,
							.volume = page ? page[9 + 2 * i] : 255};
	}
	portEXIT_CRITICAL(&lock);
}

static struct {
	unsigned serial;
	unsigned offset;
	unsigned sectors;
} pending;

bool cdda_play(uint32_t generation, uint32_t start, uint32_t end) {
	portENTER_CRITICAL(&lock);
	if (start >= end || end - start > UINT32_MAX / SECTOR_FRAMES ||
		generation != optical_generation()) {
		portEXIT_CRITICAL(&lock);
		return false;
	}
	player.serial++;
	player.generation = generation;
	player.start = player.next = start;
	player.end = end;
	player.played = 0;
	player.pausing = false;
	player.status = PLAYING;
	portEXIT_CRITICAL(&lock);
	optical_wake();
	return true;
}

void cdda_stop(void) {
	portENTER_CRITICAL(&lock);
	player.serial++;
	player.pausing = false;
	player.status = IDLE;
	player.played = 0;
	player.start = 0;
	portEXIT_CRITICAL(&lock);
}

bool cdda_pause(bool pause) {
	portENTER_CRITICAL(&lock);
	const bool active = player.status == PLAYING || player.status == PAUSED;
	if (active) {
		player.pausing = pause && player.played % SECTOR_FRAMES != 0;
		player.status = pause && !player.pausing ? PAUSED : PLAYING;
	}
	portEXIT_CRITICAL(&lock);
	if (active && !pause) {
		optical_wake();
	}
	return active;
}

uint8_t cdda_position(uint32_t* lba) {
	portENTER_CRITICAL(&lock);
	*lba = player.start +
		   (player.played ? (player.played - 1) / SECTOR_FRAMES : 0);
	const uint8_t status = player.status;
	portEXIT_CRITICAL(&lock);
	return status;
}

bool cdda_request(uint32_t generation, uint32_t* lba, unsigned* sectors) {
	portENTER_CRITICAL(&lock);
	const uint32_t filled = (player.next - player.start) * SECTOR_FRAMES;
	const bool ready = player.status == PLAYING &&
					   player.generation == generation &&
					   (!mixing || filled != 0) && player.next < player.end &&
					   filled - player.played <= BUFFER_FRAMES / 2;
	if (ready) {
		pending.serial = player.serial;
		pending.offset = filled % BUFFER_FRAMES;
		const uint32_t left = player.end - player.next;
		pending.sectors = left < BATCH ? left : BATCH;
		*lba = player.next;
		*sectors = pending.sectors;
	}
	portEXIT_CRITICAL(&lock);
	return ready;
}

void cdda_submit(const uint8_t* data) {
	if (data != NULL) {
		memcpy(samples[pending.offset], data,
			   pending.sectors * SECTOR_FRAMES * sizeof(samples[0]));
	}
	portENTER_CRITICAL(&lock);
	if (pending.serial == player.serial) {
		if (data == NULL) {
			player.status = FAILED;
		} else {
			player.next += pending.sectors;
		}
	}
	portEXIT_CRITICAL(&lock);
}

void cdda_mix(int16_t* stereo, unsigned frames) {
	portENTER_CRITICAL(&lock);
	const unsigned serial = player.serial;
	const uint32_t played = player.played;
	uint32_t available =
		player.status == PLAYING
			? (player.next - player.start) * SECTOR_FRAMES - played
			: 0;
	if (player.pausing) {
		unsigned left = SECTOR_FRAMES - played % SECTOR_FRAMES;
		if (available > left) {
			available = left;
		}
	}
	const Port ports[2] = {outputs[0], outputs[1]};
	const bool direct = ports[0].select == 1 && ports[1].select == 2 &&
						ports[0].volume == 255 && ports[1].volume == 255;
	mixing = available != 0;
	portEXIT_CRITICAL(&lock);
	if (available == 0) {
		return;
	}
	const unsigned count = frames < available ? frames : available;
	unsigned offset = played % BUFFER_FRAMES;
	for (unsigned frame = 0; frame < count; frame++) {
		for (unsigned channel = 0; channel < CHANNELS; channel++) {
			int sample = samples[offset][channel];
			if (!direct) {
				const Port port = ports[channel];
				sample = (port.select & 1 ? samples[offset][0] : 0) +
						 (port.select & 2 ? samples[offset][1] : 0);
				if (port.select == 3) {
					sample /= 2;
				}
				sample = port.volume ? sample * (port.volume + 1) / 256 : 0;
			}
			const int sum = *stereo + sample;
			*stereo++ = (int16_t)(sum > INT16_MAX   ? INT16_MAX
								  : sum < INT16_MIN ? INT16_MIN
													: sum);
		}
		if (++offset == BUFFER_FRAMES) {
			offset = 0;
		}
	}
	portENTER_CRITICAL(&lock);
	mixing = false;
	if (player.serial == serial) {
		player.played += count;
		if (player.played == (player.end - player.start) * SECTOR_FRAMES) {
			player.status = COMPLETE;
		} else if (player.pausing && player.played % SECTOR_FRAMES == 0) {
			player.status = PAUSED;
			player.pausing = false;
		}
	}
	portEXIT_CRITICAL(&lock);
}
