#include "capture.h"

#include <inttypes.h>
#include <stdatomic.h>

#include "capture-files.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "machine.h"
#include "priority.h"
#include "psram.h"
#include "service.h"
#include "task-stacks.h"

enum { POLL_MS = 100 };

typedef enum { CAPTURE_IDLE, CAPTURE_ON, CAPTURE_ENDING } CaptureState;

static StreamBufferHandle_t pending;
static uint8_t* chunk;
static TaskHandle_t worker;
static CaptureFiles files;
static atomic_int state;
static atomic_uint submitted;
static atomic_uint longest_pause_us;
static uint64_t arrived_us;

void sound_capture_write(const int16_t* stereo, size_t frames) {
	if (atomic_load(&state) != CAPTURE_ON) {
		return;
	}
	const uint64_t now_us = machine_clock_us();
	const unsigned pause_us = (unsigned)(now_us - arrived_us);
	if (arrived_us != 0 && pause_us > atomic_load(&longest_pause_us)) {
		atomic_store(&longest_pause_us, pause_us);
	}
	arrived_us = now_us;
	const size_t bytes = frames * PCM_FRAME_BYTES;
	atomic_fetch_add(&submitted, (unsigned)frames);
	if (xStreamBufferSpacesAvailable(pending) < bytes) {
		return;
	}
	(void)xStreamBufferSend(pending, stereo, bytes, 0);
}

static void record(void) {
	uint64_t slowest_us = 0;
	bool ok = true;
	for (;;) {
		const bool ending = atomic_load(&state) != CAPTURE_ON;
		size_t length = 0;
		while (length < CAPTURE_CHUNK_BYTES) {
			const size_t got = xStreamBufferReceive(
				pending, chunk + length, CAPTURE_CHUNK_BYTES - length,
				ending ? 0 : pdMS_TO_TICKS(POLL_MS));
			if (got == 0) {
				break;
			}
			length += got;
		}
		const uint64_t began_us = machine_clock_us();
		ok = capture_files_write(&files, (const int16_t*)chunk,
								 length / PCM_FRAME_BYTES);
		const uint64_t took_us = machine_clock_us() - began_us;
		slowest_us = took_us > slowest_us ? took_us : slowest_us;
		if (!ok || (ending && length == 0)) {
			break;
		}
	}
	atomic_store(&state, CAPTURE_ENDING);
	ok = capture_files_stop(&files) && ok;
	service_console_printf(
		"Sound recording %s: %u frames written, %u lost, longest pause between "
		"blocks %u us, slowest card write %" PRIu64 " us.",
		ok ? "ended" : "failed, the SD card did not take it", files.written,
		atomic_load(&submitted) - files.written, atomic_load(&longest_pause_us),
		slowest_us);
	atomic_store(&state, CAPTURE_IDLE);
}

static void record_audio(void* unused) {
	(void)unused;
	for (;;) {
		(void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
		record();
	}
}

static bool start_worker(void) {
#ifdef CONFIG_IDF_TARGET_LINUX
	return xTaskCreatePinnedToCore(record_audio, "capture", STACK_CAPTURE, NULL,
								   PRIORITY_CAPTURE, &worker,
								   CORE_DEVICES) == pdPASS;
#else
	static StaticTask_t control;
	static StackType_t* stack;
	if (stack == NULL) {
		stack = psram_take(PSRAM_CAPTURE, STACK_CAPTURE);
	}
	if (stack != NULL) {
		worker = xTaskCreateStaticPinnedToCore(
			record_audio, "capture", STACK_CAPTURE, NULL, PRIORITY_CAPTURE,
			stack, &control, CORE_DEVICES);
	}
	return worker != NULL;
#endif
}

static bool prepare(void) {
	static StaticStreamBuffer_t control;
	static uint8_t* storage;
	if (storage == NULL) {
		storage = psram_take(PSRAM_CAPTURE, CAPTURE_PENDING_BYTES + 1);
	}
	if (chunk == NULL) {
		chunk = psram_take(PSRAM_CAPTURE, CAPTURE_CHUNK_BYTES);
	}
	if (storage == NULL || chunk == NULL) {
		return false;
	}
	pending = xStreamBufferCreateStatic(CAPTURE_PENDING_BYTES + 1, 1, storage,
										&control);
	return pending != NULL && (worker != NULL || start_worker());
}

void sound_capture(const char* root, bool on) {
	const int now = atomic_load(&state);
	if (!on) {
		if (now == CAPTURE_ON) {
			int expected = CAPTURE_ON;
			(void)atomic_compare_exchange_strong(&state, &expected,
												 CAPTURE_ENDING);
		} else {
			service_console_printf("Sound is not being recorded.");
		}
		return;
	}
	if (now != CAPTURE_IDLE) {
		service_console_printf("Sound is already being recorded.");
		return;
	}
	if (root == NULL || !capture_files_start(&files, root)) {
		service_console_printf(
			"Sound was not recorded, the audio-capture folder is unavailable.");
		return;
	}
	if (!prepare()) {
		service_console_printf("Sound was not recorded, memory is short.");
		return;
	}
	atomic_store(&submitted, 0);
	atomic_store(&longest_pause_us, 0);
	arrived_us = 0;
	atomic_store(&state, CAPTURE_ON);
	xTaskNotifyGive(worker);
	service_console_printf(
		"Recording sound to audio-capture. The last %d captures of %d s stay.",
		CAPTURE_FILES, CAPTURE_SECONDS);
}
