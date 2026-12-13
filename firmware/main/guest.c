#include "guest.h"

#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "budget.h"
#include "debug-console.h"
#include "esp_random.h"
#include "floppy.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "led.h"
#include "machine.h"
#include "preboot.h"
#include "priority.h"
#include "screen.h"
#include "splash.h"
#include "storage-io.h"
#include "storage.h"

#ifndef CONFIG_IDF_TARGET_LINUX
#include "freertos/idf_additions.h"
#endif

enum {
	EVENTS = 128,
	KEY_GAP_US = 10000,
	PATH = 384,
	STOPPED_POLL_MS = 20,
	TEXT_WAIT_MS = 1000,
	FLOPPY_DRAIN_MS = 1000,
	BLANK_WIDTH = 640,
	BLANK_HEIGHT = 480,
	FLOPPY = SERVICE_DRIVE_FLOPPY,
	CDROM = SERVICE_DRIVE_CDROM,
	DRIVES = 2,
	KEYS = 256,
	REFRESH_MS = 500,
	FACTS_STACK = 6144,
	SPLASH_STACK = 4096,
	PREBOOT_X = (GUEST_CANVAS_WIDTH - PREBOOT_WIDTH) / 2,
	PREBOOT_Y = (GUEST_CANVAS_HEIGHT - PREBOOT_HEIGHT) / 2,
};

#define DECIMAL_GB 1000000000ULL
#define DECIMAL_MB 1000000ULL

typedef enum {
	EVENT_KEY,
	EVENT_MOUSE,
	EVENT_RESET,
	EVENT_MEDIA,
	EVENT_SHOWN,
	EVENT_FACTS
} EventKind;

typedef struct {
	uint8_t kind;
	uint8_t buttons;
	int16_t a;
	int16_t b;
	int16_t c;
} Event;

static const char* const STATE_NAMES[] = {"running", "stopped", "off",
										  "preboot"};

static Machine* machine;
static MachineConfig settings;
static const char* media_root;
static uint32_t* canvas;
static Picture picture;
static SemaphoreHandle_t splash_left;
static atomic_bool splash_finished;
static atomic_bool splash_blank;
static atomic_uint startup_years = SPLASH_YEARS;
static _Atomic(TextScreen*) text_request;
static QueueHandle_t events;
static SemaphoreHandle_t text_user;
static SemaphoreHandle_t text_done;
static SemaphoreHandle_t media_lock;
static atomic_int state;
static GuestNet* network;
static void (*leds)(unsigned ps2_leds);
static void (*user_led)(bool lit);
static atomic_bool led_lit;
static atomic_uint led_accesses;
static void (*sound_sink)(const int16_t* stereo, size_t frames,
						  uint64_t shortfall);
static Ethernet* ethernet;
static char cd_request[PATH];
static Floppy floppy;
static Floppy requested;
static char revision[SERVICE_REVISION];
static char floppy_error[FLOPPY_ERROR];
static bool deferred;
static TickType_t drain_started;
static bool pending[DRIVES];
static char inserted[PATH];
static char disk[PATH];
static char disks[2][PATH];
static char* attached = disks[0];
static bool disk_fixed;
static const char* version;
static void (*address)(char* url, size_t capacity);
static bool (*keyboard)(void);
static PrebootMemory* pre;
static bool screen_up;
static bool save_failed;
static SemaphoreHandle_t fresh_lock;
static SemaphoreHandle_t prepared;
static const GuestConfig* startup;
static bool ready;
static atomic_bool facts_wanted;
static StorageCard last_card = STORAGE_CARD_READY;
static _Atomic bool counting;
static _Atomic unsigned screen_presses;
static bool painted;
static uint8_t guest_keys[KEYS / 8];
static uint8_t screen_keys[KEYS / 8];

static bool stored(char* resolved, const char* path) {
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
	const int length = snprintf(resolved, PATH, "%s%s%s", media_root,
								path[0] == '/' ? "" : "/", path);
	return length > 0 && length < PATH;
}

static const char* relative_media(const char* path) {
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

static void record_cdrom(const char* path) {
	const char* relative = relative_media(path);
	if (path[0] != '\0' && strncmp(relative, "/discs/", 7) != 0) {
		return;
	}
	char record[PATH];
	char folder[PATH];
	if (!stored(record, "/discs/.inserted") || !stored(folder, "/discs")) {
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

static void redraw(void* unused, int x, int y, int width, int height) {
	(void)unused;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static void light(void) {
	static unsigned shown;
	const unsigned guest_leds = machine_leds(machine);
	if (leds != NULL && guest_leds != shown) {
		shown = guest_leds;
		leds(guest_leds);
	}
}

static void blink(TimerHandle_t timer) {
	(void)timer;
	static LedMemory memory;
	const bool lit = led_tick(&memory, atomic_load(&state) == MACHINE_RUNNING,
							  storage_accessed());
	atomic_store(&led_lit, lit);
	atomic_store(&led_accesses, memory.accesses);
	if (user_led != NULL) {
		user_led(lit);
	}
}

static void paint(void) {
	if (pre->screen.changed) {
		static PrebootCells next;
		preboot_cells(&pre->screen, next);
		pre->screen.changed = false;
		if (memcmp(next, pre->cells, sizeof(next)) != 0) {
			memcpy(pre->cells, next, sizeof(next));
			painted = false;
		}
	}
	if (!painted && picture_draw_begin(&picture)) {
		preboot_draw(pre->cells,
					 canvas + (PREBOOT_Y * GUEST_CANVAS_WIDTH) + PREBOOT_X,
					 GUEST_CANVAS_WIDTH);
		picture_draw_end(&picture, PREBOOT_X, PREBOOT_Y, PREBOOT_WIDTH,
						 PREBOOT_HEIGHT);
		painted = true;
	}
	TextScreen* request = atomic_exchange(&text_request, NULL);
	if (request != NULL) {
		preboot_text(pre->cells, pre->rows);
		memset(request, 0, sizeof(*request));
		for (int row = 0; row < PREBOOT_ROWS; row++) {
			memcpy(request->rows[row], pre->rows[row], PREBOOT_LINE);
		}
		request->width = PREBOOT_COLUMNS;
		request->height = PREBOOT_ROWS;
		xSemaphoreGive(text_done);
	}
}

static void draw(void) {
	if (screen_up) {
		paint();
		return;
	}
	machine_draw(machine);
	if (machine_text_take(machine, &text_request)) {
		xSemaphoreGive(text_done);
	}
}

static void change_media(int drive) {
	if (drive == FLOPPY) {
		bool busy = machine_floppy_busy(machine);
		if (busy && !deferred) {
			drain_started = xTaskGetTickCount();
			deferred = true;
			return;
		}
		if (busy && xTaskGetTickCount() - drain_started <
						pdMS_TO_TICKS(FLOPPY_DRAIN_MS)) {
			return;
		}
		deferred = false;
		char error[FLOPPY_ERROR] = "";
		xSemaphoreTake(media_lock, portMAX_DELAY);
		Floppy next = requested;
		xSemaphoreGive(media_lock);
		bool ok = !busy && floppy_change(machine, &floppy, &next, error);
		if (!ok && !error[0]) {
			(void)snprintf(error, sizeof(error), "%s",
						   busy ? "Drive A is still transferring data."
								: "Cannot change the floppy.");
		}
		xSemaphoreTake(media_lock, portMAX_DELAY);
		if (ok) {
			floppy = next;
		}
		memcpy(floppy_error, error, sizeof(floppy_error));
		pending[FLOPPY] = false;
		xSemaphoreGive(media_lock);
		service_console_printf(
			"Drive A: %s",
			ok ? (next.source[0] ? next.backing : "empty") : error);
		return;
	}
	xSemaphoreTake(media_lock, portMAX_DELAY);
	char path[PATH];
	memcpy(path, cd_request, sizeof(path));
	xSemaphoreGive(media_lock);
	const char* file = path[0] ? path : NULL;
	int result = machine_cdrom(machine, file);
	if (!result) {
		record_cdrom(path);
	}
	xSemaphoreTake(media_lock, portMAX_DELAY);
	if (!result) {
		memcpy(inserted, path, sizeof(inserted));
	}
	pending[CDROM] = false;
	xSemaphoreGive(media_lock);
	service_console_printf(
		result == 0 ? "CD-ROM drive: %s" : "CD-ROM drive: could not open %s",
		file ? file : "empty");
}

static void show(bool reset);
static void start(void);
static void refresh(void);
static void take_facts(void);
static const char* active_image(void);
static const char* recorded_disc(void);
static void facts(void* unused);

static bool held(const uint8_t* keys, int code) {
	return code >= 0 && code < KEYS &&
		   (keys[code / 8] & (1U << (code % 8))) != 0;
}

static void hold(uint8_t* keys, int code, bool down) {
	if (code >= 0 && code < KEYS) {
		keys[code / 8] = (uint8_t)(down ? keys[code / 8] | (1U << (code % 8))
										: keys[code / 8] & ~(1U << (code % 8)));
	}
}

static void press(int code, bool down) {
	if (held(screen_keys, code)) {
		hold(screen_keys, code, down);
		return;
	}
	if (!screen_up) {
		hold(guest_keys, code, down);
		machine_key(machine, down, code);
		return;
	}
	if (!down || held(guest_keys, code)) {
		hold(guest_keys, code, down);
	} else {
		hold(screen_keys, code, true);
		atomic_fetch_add(&screen_presses, 1U);
		if (preboot_key(&pre->screen, code) == PREBOOT_START) {
			start();
		}
	}
}

static uint32_t now_ms(void) {
	return (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount());
}

static void apply(const Event* event) {
	switch (event->kind) {
		case EVENT_KEY:
			press(event->a, event->b != 0);
			break;
		case EVENT_MOUSE:
			machine_mouse(machine, event->a, event->b, event->c,
						  event->buttons);
			break;
		case EVENT_RESET:
			show(true);
			break;
		case EVENT_FACTS:
			take_facts();
			break;
		case EVENT_SHOWN:
			preboot_restart_countdown(&pre->screen, now_ms());
			break;
		default:
			change_media(event->a);
			break;
	}
}

static int receive_frame(void* context, const uint8_t* frame, size_t size,
						 uint64_t time_us) {
	return guestnet_receive(context, frame, size, time_us);
}

static void sound(void) {
	static int16_t block[MACHINE_SOUND_FRAMES * 2];
	while (machine_audio_due(machine)) {
		machine_sound(machine, block, MACHINE_SOUND_FRAMES);
		service_sound_write(block, MACHINE_SOUND_FRAMES);
		if (sound_sink != NULL) {
			sound_sink(block, MACHINE_SOUND_FRAMES,
					   machine_sound_shortfall(machine));
		}
	}
}

static void splash(void* unused) {
	(void)unused;
	const uint32_t started = now_ms();
	unsigned shown = SPLASH_YEARS + 1;
	while (!atomic_load(&splash_blank)) {
		const bool finished = atomic_load(&splash_finished);
		const unsigned years = splash_years(now_ms() - started, finished);
		if (years != shown && picture_draw_begin(&picture)) {
			splash_draw(years,
						canvas + (PREBOOT_Y * GUEST_CANVAS_WIDTH) + PREBOOT_X,
						GUEST_CANVAS_WIDTH);
			picture_draw_end(&picture, PREBOOT_X, PREBOOT_Y, PREBOOT_WIDTH,
							 PREBOOT_HEIGHT);
			shown = years;
			atomic_store(&startup_years, years);
		}
		if (finished && shown == years) {
			vTaskDelay(pdMS_TO_TICKS(SPLASH_HOLD_MS));
			break;
		}
		vTaskDelay(pdMS_TO_TICKS(STOPPED_POLL_MS));
	}
	while (atomic_load(&splash_blank) && !picture_draw_begin(&picture)) {
		vTaskDelay(1);
	}
	if (atomic_load(&splash_blank)) {
		picture_draw_end(&picture, 0, 0, 0, 0);
	}
	atomic_store(&startup_years, SPLASH_YEARS);
	xSemaphoreGive(splash_left);
	vTaskDelete(NULL);
}

static void leave_splash(bool blank) {
	if (splash_left == NULL) {
		return;
	}
	atomic_store(blank ? &splash_blank : &splash_finished, true);
	xSemaphoreTake(splash_left, portMAX_DELAY);
	vSemaphoreDelete(splash_left);
	splash_left = NULL;
}

static bool prepare(const GuestConfig* config) {
	floppy_recover();
	disk_fixed = config->disk != NULL;
	settings.boot.disk = disk_fixed ? config->disk : active_image();
	(void)snprintf(attached, PATH, "%s",
				   settings.boot.disk != NULL ? settings.boot.disk : "");
	settings.boot.disk = attached[0] ? attached : NULL;
	settings.pc.fdd[0] = config->floppy;
	const char* cdrom = config->cdrom;
	if (cdrom != NULL && cdrom[0] != '\0') {
		(void)snprintf(inserted, PATH, "%s", cdrom);
		cdrom = inserted;
	} else if (cdrom == NULL) {
		cdrom = recorded_disc();
	} else {
		cdrom = NULL;
	}
	if (cdrom != NULL) {
		settings.pc.disks[2] = cdrom;
		settings.pc.iscd[2] = 1;
	}
	machine = machine_new(&settings, redraw, NULL, canvas);
	if (machine == NULL || xTaskCreate(facts, "guest facts", FACTS_STACK, NULL,
									   PRIORITY_GUEST, NULL) != pdPASS) {
		return false;
	}
	network = machine_network_port(
		machine, ethernet != NULL ? ethernet_guest_send : NULL, ethernet,
		config->base_mac);
	if (config->cdrom != NULL) {
		record_cdrom(inserted);
	}
	service_console_printf(
		"Guest started. Hard disk %s, drive A: %s, CD-ROM drive %s.",
		settings.boot.disk != NULL ? settings.boot.disk : "none",
		settings.pc.fdd[0] != NULL ? settings.pc.fdd[0] : "empty",
		cdrom != NULL ? cdrom : "empty");
	static StaticTimer_t ticker;
	(void)xTimerStart(xTimerCreateStatic("led", pdMS_TO_TICKS(LED_TICK_MS),
										 pdTRUE, NULL, blink, &ticker),
					  portMAX_DELAY);
	return true;
}

static void run(void* unused) {
	(void)unused;
	ready = prepare(startup);
	xSemaphoreGive(prepared);
	if (!ready) {
		vTaskDelete(NULL);
	}
	leave_splash(false);
	bool storage_lost = false;
	uint64_t key_due_us = 0;
	show(false);
	for (;;) {
		if (deferred) {
			change_media(FLOPPY);
		}
		Event event;
		while (machine_clock_us() >= key_due_us &&
			   xQueueReceive(events, &event, 0) == pdTRUE) {
			apply(&event);
			if (event.kind == EVENT_KEY) {
				key_due_us = machine_clock_us() + KEY_GAP_US;
			}
		}
		if (ethernet != NULL) {
			ethernet_guest_step(ethernet, receive_frame, network);
		}
		atomic_store(&facts_wanted, screen_up);
		if (screen_up) {
			if (preboot_tick(&pre->screen, now_ms()) == PREBOOT_START) {
				start();
			}
			atomic_store(&counting, screen_up && pre->screen.counting);
			draw();
			Event next;
			(void)xQueuePeek(events, &next, pdMS_TO_TICKS(STOPPED_POLL_MS));
			continue;
		}
		if (!storage_available()) {
			atomic_store(&state, MACHINE_STOPPED);
			if (!storage_lost) {
				service_console_printf(
					"Guest paused because storage is unavailable. Reinsert the "
					"SD card and reboot.");
				storage_lost = true;
			}
			draw();
			vTaskDelay(pdMS_TO_TICKS(STOPPED_POLL_MS));
			continue;
		}
		const MachineState before = (MachineState)atomic_load(&state);
		const MachineState now = machine_step(machine);
		if (now == MACHINE_RESET) {
			show(true);
			continue;
		}
		draw();
		atomic_store(&state, now);
		if (now == MACHINE_RUNNING) {
			sound();
		}
		light();
		const MachineStop* stop = machine_stop(machine);
		if (now != before && stop != NULL) {
			service_console_printf(
				"Guest stopped: %s at %04X:%08X. Type reset to restart it.",
				stop->reason, (unsigned)stop->cs, (unsigned)stop->ip);
		} else if (now != before && now == MACHINE_OFF) {
			service_console_printf(
				"Guest switched off. Type reset to restart it.");
		}
		if (now != MACHINE_RUNNING) {
			vTaskDelay(pdMS_TO_TICKS(STOPPED_POLL_MS));
		}
	}
}

static void key(void* context, int code, bool down) {
	(void)context;
	const Event event = {.kind = EVENT_KEY, .a = (int16_t)code, .b = down};
	xQueueSend(events, &event, portMAX_DELAY);
}

static void mouse(void* context, int dx, int dy, int wheel, unsigned buttons) {
	(void)context;
	const Event event = {.kind = EVENT_MOUSE,
						 .a = (int16_t)dx,
						 .b = (int16_t)dy,
						 .c = (int16_t)wheel,
						 .buttons = (uint8_t)buttons};
	xQueueSend(events, &event, portMAX_DELAY);
}

static void new_revision(void) {
	(void)snprintf(revision, sizeof(revision), "%08x%08x",
				   (unsigned)esp_random(), (unsigned)esp_random());
}

static bool request_floppy(void* context, const char* file,
						   const char* expected, bool read_write, bool fork,
						   char* receipt) {
	(void)context;
	if (file && (strlen(file) >= PATH || !storage_public_path(file) ||
				 storage_same_path(file, media_root))) {
		return false;
	}
	xSemaphoreTake(media_lock, portMAX_DELAY);
	if (pending[FLOPPY] || (expected && strcmp(expected, revision))) {
		xSemaphoreGive(media_lock);
		return false;
	}
	bool same = false;
	if (file && !fork) {
		char backing[PATH], observed[SERVICE_REVISION];
		memcpy(backing, floppy.backing, sizeof(backing));
		memcpy(observed, revision, sizeof(observed));
		xSemaphoreGive(media_lock);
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
		xSemaphoreTake(media_lock, portMAX_DELAY);
		same = mounted && !floppy.snapshot[0];
		if (strcmp(observed, revision) ||
			(same && read_write != floppy.read_write)) {
			xSemaphoreGive(media_lock);
			return false;
		}
	}
	new_revision();
	if (receipt) {
		memcpy(receipt, revision, strlen(revision) + 1);
	}
	floppy_error[0] = 0;
	if (same) {
		(void)snprintf(floppy.source, sizeof(floppy.source), "%s", file);
		(void)snprintf(floppy.backing, sizeof(floppy.backing), "%s", file);
		floppy.fork = false;
		xSemaphoreGive(media_lock);
		return true;
	}
	requested = (Floppy){.read_write = read_write, .fork = fork};
	if (file) {
		(void)snprintf(requested.source, sizeof(requested.source), "%s", file);
	}
	pending[FLOPPY] = true;
	xSemaphoreGive(media_lock);
	const Event event = {.kind = EVENT_MEDIA, .a = FLOPPY};
	return xQueueSend(events, &event, portMAX_DELAY) == pdTRUE;
}

static bool insert(void* context, ServiceDrive drive, const char* file,
				   const char* expected) {
	if (drive == FLOPPY) {
		return request_floppy(context, file, expected, false, false, NULL);
	}
	if (drive != CDROM ||
		(file && (strlen(file) >= PATH || !storage_public_path(file)))) {
		return false;
	}
	xSemaphoreTake(media_lock, portMAX_DELAY);
	if (pending[CDROM] ||
		(expected &&
		 (expected[0] ? strcmp(expected, relative_media(inserted)) != 0
					  : inserted[0] != 0))) {
		xSemaphoreGive(media_lock);
		return false;
	}
	pending[CDROM] = true;
	(void)snprintf(cd_request, sizeof(cd_request), "%s", file ? file : "");
	xSemaphoreGive(media_lock);
	const Event event = {.kind = EVENT_MEDIA, .a = CDROM};
	return xQueueSend(events, &event, portMAX_DELAY) == pdTRUE;
}

static void reset(void* context) {
	(void)context;
	const Event event = {.kind = EVENT_RESET};
	xQueueSend(events, &event, portMAX_DELAY);
}

static void describe(void* context) {
	(void)context;
	service_console_printf(
		"Guest %s. Speed %s, %llu clocks per second. 387 %s.",
		STATE_NAMES[atomic_load(&state)], settings.boot.clock->name,
		(unsigned long long)settings.boot.clock->clock_hz,
		settings.boot.fpu ? "present" : "absent");
}

static bool frame_acquire(void* context, ServiceFrame* frame) {
	(void)context;
	PictureView view;
	if (machine == NULL ||
		!picture_read_begin(machine_picture_source(machine), &view)) {
		return false;
	}
	*frame = view.pixels != NULL ? (ServiceFrame){.xrgb8888 = view.pixels,
												  .width = (int)view.width,
												  .height = (int)view.height,
												  .stride = (int)view.stride}
								 : (ServiceFrame){.width = BLANK_WIDTH,
												  .height = BLANK_HEIGHT,
												  .stride = BLANK_WIDTH};
	return true;
}

static void frame_release(void* context) {
	(void)context;
	picture_read_end(machine_picture_source(machine));
}

static bool image_named(const char* name);

static size_t quoted(char* json, size_t capacity, const char* text) {
	if (!text) {
		if (capacity < 5) {
			return 0;
		}
		memcpy(json, "null", strlen("null") + 1);
		return 4;
	}
	if (capacity < 3) {
		return 0;
	}
	size_t used = 0;
	json[used++] = '"';
	for (const char* p = text; *p != '\0'; p++) {
		const unsigned char c = (unsigned char)*p;
		if (used + 8 >= capacity) {
			return 0;
		}
		if (c < 0x20) {
			used += (size_t)snprintf(json + used, 7, "\\u%04x", c);
		} else {
			if (c == '"' || c == '\\') {
				json[used++] = '\\';
			}
			json[used++] = *p;
		}
	}
	json[used++] = '"';
	json[used] = 0;
	return used;
}

static const char* reported(const char* path) {
	const char* relative = relative_media(path);
	return *path && !*relative ? NULL : relative;
}

static size_t drive_status(char* json, size_t capacity) {
	size_t used = quoted(json, capacity, reported(inserted));
	if (!used) {
		return 0;
	}
	int n = snprintf(
		json + used, capacity - used,
		",\"floppy\":{\"revision\":\"%s\",\"pending\":%s,\"outcome\":\"%s\","
		"\"read_write\":%s,\"fork\":%s",
		revision, pending[FLOPPY] ? "true" : "false",
		floppy_error[0] ? "failed" : "ok", floppy.read_write ? "true" : "false",
		floppy.fork ? "true" : "false");
	if (n < 0 || (size_t)n >= capacity - used) {
		return 0;
	}
	used += (size_t)n;
	const char* fields[] = {"source", "backing", "error"};
	const char* values[] = {reported(floppy.source), reported(floppy.backing),
							floppy_error};
	for (size_t i = 0; i < 3; i++) {
		n = snprintf(json + used, capacity - used, ",\"%s\":", fields[i]);
		if (n < 0 || (size_t)n >= capacity - used) {
			return 0;
		}
		used += (size_t)n;
		size_t count = quoted(json + used, capacity - used, values[i]);
		if (!count) {
			return 0;
		}
		used += count;
	}
	if (capacity - used < 3) {
		return 0;
	}
	memcpy(json + used, "}}", strlen("}}") + 1);
	return used + 2;
}

static size_t status(void* context, char* json, size_t capacity) {
	(void)context;
	const ConsoleSettings stored = console_settings();
	xSemaphoreTake(media_lock, portMAX_DELAY);
	const char* disk_path = settings.boot.disk;
	const char* relative = disk_path ? relative_media(disk_path) : "";
	char image[PREBOOT_NAME + 16] = "";
	if (!disk_path ||
		(strncmp(relative, "/images/", 8) == 0 && image_named(relative + 8))) {
		(void)snprintf(image, sizeof(image), "\"attached\":\"%s\",",
					   disk_path ? relative + 8 : "");
	}
	const int length = snprintf(
		json, capacity,
		"{\"name\":\"guest\",\"state\":\"%s\",\"led\":%s,"
		"\"accesses\":%u,\"speed\":\"%s\",\"fpu\":%s,\"preboot\":%s,"
		"\"countdown\":%u,"
		"\"counting\":%s,\"screen_keys\":%u,%s\"cdrom\":",
		STATE_NAMES[atomic_load(&state)],
		atomic_load(&led_lit) ? "true" : "false", atomic_load(&led_accesses),
		settings.boot.clock->name, settings.boot.fpu ? "true" : "false",
		stored.skip_preboot ? "false" : "true", stored.countdown_s,
		atomic_load(&counting) ? "true" : "false", atomic_load(&screen_presses),
		image);
	if (length < 0 || (size_t)length >= capacity) {
		xSemaphoreGive(media_lock);
		return 0;
	}
	size_t used = (size_t)length;
	size_t drives = drive_status(json + used, capacity - used);
	xSemaphoreGive(media_lock);
	return drives ? used + drives : 0;
}

static bool text(void* context, char* rows, size_t capacity,
				 size_t* length_out) {
	(void)context;
	*length_out = 0;
	TextScreen* screen = psram_take(PSRAM_TEXT, sizeof(*screen));
	if (screen == NULL) {
		return false;
	}
	if (xSemaphoreTake(text_user, pdMS_TO_TICKS(2 * TEXT_WAIT_MS)) != pdTRUE) {
		psram_give(PSRAM_TEXT, screen);
		return false;
	}
	atomic_store(&text_request, screen);
	bool served =
		xSemaphoreTake(text_done, pdMS_TO_TICKS(TEXT_WAIT_MS)) == pdTRUE;
	if (!served && atomic_exchange(&text_request, NULL) == NULL) {
		served = xSemaphoreTake(text_done, portMAX_DELAY) == pdTRUE;
	}
	xSemaphoreGive(text_user);
	if (!served) {
		psram_give(PSRAM_TEXT, screen);
		return false;
	}
	size_t used = 0;
	for (int row = 0; row < screen->height; row++) {
		size_t length = strlen(screen->rows[row]);
		while (length > 0 && screen->rows[row][length - 1] == ' ') {
			length--;
		}
		if (used + 1 >= capacity) {
			break;
		}
		used += screen_utf8(screen->rows[row], length, rows + used,
							capacity - used - 1);
		rows[used++] = '\n';
	}
	psram_give(PSRAM_TEXT, screen);
	*length_out = used;
	return true;
}

static bool image_path(char* resolved, const char* name) {
	char path[PATH];
	return name[0] != '\0' &&
		   snprintf(path, sizeof(path), "/images/%s", name) <
			   (int)sizeof(path) &&
		   stored(resolved, path);
}

static const char* active_image(void) {
	char name[PREBOOT_NAME];
	(void)storage_active(name, sizeof(name));
	struct stat details;
	if (!image_path(disk, name)) {
		return NULL;
	}
	if (stat(disk, &details) != 0 || !S_ISREG(details.st_mode)) {
		service_console_printf(
			"Disk image %s is unavailable. The Guest has no hard disk.", name);
		return NULL;
	}
	return disk;
}

static bool image_named(const char* name) {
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

static void list_images(PrebootSetup* truth) {
	char folder[PATH];
	storage_lock();
	DIR* directory = stored(folder, "/images") ? opendir(folder) : NULL;
	const struct dirent* item = NULL;
	while (directory != NULL && (item = readdir(directory)) != NULL) {
		char path[PATH];
		struct stat details;
		if (image_named(item->d_name) && image_path(path, item->d_name) &&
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

static void choose_image(PrebootSetup* truth) {
	(void)storage_active(truth->active, sizeof(truth->active));
	list_images(truth);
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

static void describe_card(PrebootSetup* truth, char* text, size_t capacity) {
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

static void gather(PrebootSetup* truth) {
	const ConsoleSettings stored = console_settings();
	const MachineSpeed* speed = machine_speed(stored.speed);
	char url[64] = "No network address";
	char card[48];
	memset(truth, 0, sizeof(*truth));
	truth->fpu = stored.fpu;
	truth->speed = speed != NULL ? speed->name : NULL;
	truth->countdown_s = stored.countdown_s;
	truth->no_keyboard = keyboard != NULL && !keyboard();
	if (address != NULL) {
		address(url, sizeof(url));
	}
	describe_card(truth, card, sizeof(card));
	(void)snprintf(truth->facts[0][0], PREBOOT_LINE, "%s", url);
	(void)snprintf(truth->facts[0][1], PREBOOT_LINE, "%s", card);
	(void)snprintf(truth->facts[1][0], PREBOOT_LINE, "Firmware %s",
				   version != NULL ? version : "unknown");
	(void)snprintf(truth->facts[1][1], PREBOOT_LINE, "Guest RAM %u MB",
				   (unsigned)(settings.pc.mem_size / (1024 * 1024)));
	if (disk_fixed) {
		const char* slash = strrchr(attached, '/');
		struct stat details;
		(void)snprintf(truth->images[0].name, PREBOOT_NAME, "%s",
					   slash != NULL ? slash + 1 : attached);
		truth->images[0].megabytes =
			stat(attached, &details) == 0
				? (uint32_t)(details.st_size / (1024 * 1024))
				: 0U;
		truth->images_count = 1;
		truth->images_total = 1;
		(void)snprintf(truth->active, sizeof(truth->active), "%s",
					   truth->images[0].name);
		(void)snprintf(truth->sentence, sizeof(truth->sentence),
					   "ESP386_DISK fixes the Disk image of this Mac process.");
	} else if (!truth->blocked) {
		choose_image(truth);
	}
}

static void refresh(void) {
	gather(&pre->setup);
	preboot_update(&pre->screen, &pre->setup);
}

static PrebootSetup fresh;

static void facts(void* unused) {
	(void)unused;
	static PrebootSetup gathered;
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(REFRESH_MS));
		if (!atomic_load(&facts_wanted)) {
			continue;
		}
		gather(&gathered);
		xSemaphoreTake(fresh_lock, portMAX_DELAY);
		fresh = gathered;
		xSemaphoreGive(fresh_lock);
		const Event event = {.kind = EVENT_FACTS};
		(void)xQueueSend(events, &event, 0);
	}
}

static void take_facts(void) {
	if (!screen_up) {
		return;
	}
	xSemaphoreTake(fresh_lock, portMAX_DELAY);
	pre->setup = fresh;
	xSemaphoreGive(fresh_lock);
	preboot_update(&pre->screen, &pre->setup);
}

static void show(bool reset) {
	gather(&pre->setup);
	save_failed = false;
	atomic_store(&state, MACHINE_RESET);
	preboot_show(&pre->screen, &pre->setup, now_ms());
	const bool skip = console_settings().skip_preboot && !pre->setup.blocked;
	if (reset) {
		service_console_printf("Guest reset. The Pre-boot screen is %s.",
							   skip ? "skipped" : "shown");
	}
	screen_up = true;
	painted = false;
	if (skip) {
		start();
	}
}

static bool save(const MachineSpeed* speed, bool fpu, const char* image) {
	bool saved = true;
	ConsoleSettings chosen = console_settings();
	if (chosen.fpu != fpu || strcmp(chosen.speed, speed->name) != 0) {
		chosen.fpu = fpu;
		(void)snprintf(chosen.speed, sizeof(chosen.speed), "%s", speed->name);
		saved = console_settings_put(&chosen) == ESP_OK;
	}
	if (!disk_fixed && strcmp(pre->setup.active, image) != 0) {
		saved = storage_choose(image) == 0 && saved;
	}
	return saved;
}

static void start(void) {
	char image[PREBOOT_NAME];
	const PrebootImage* chosen = preboot_image(&pre->screen);
	(void)snprintf(image, sizeof(image), "%s",
				   chosen != NULL ? chosen->name : "");
	refresh();
	chosen = preboot_image(&pre->screen);
	if (strcmp(image, chosen != NULL ? chosen->name : "") != 0 ||
		pre->setup.blocked) {
		return;
	}
	const MachineSpeed* speed = machine_speed(preboot_speed(&pre->screen));
	const bool fpu = preboot_fpu(&pre->screen);
	if (!save(speed, fpu, image)) {
		service_console_printf("The choice could not be saved.");
		if (!save_failed && !pre->setup.no_keyboard) {
			save_failed = true;
			preboot_say(&pre->screen,
						"The choice could not be saved. Enter starts the "
						"Guest anyway.");
			return;
		}
	}
	char* path = attached == disks[0] ? disks[1] : disks[0];
	MachineBoot boot = {.clock = speed, .fpu = fpu, .disk = settings.boot.disk};
	if (!disk_fixed) {
		boot.disk = image[0] && image_path(path, image) ? path : NULL;
	}
	if (machine_boot(machine, boot) != 0) {
		service_console_printf(
			"Disk image %s cannot be opened. The Guest has no hard disk.",
			boot.disk);
		boot.disk = NULL;
		if (machine_boot(machine, boot) != 0) {
			return;
		}
	}
	xSemaphoreTake(media_lock, portMAX_DELAY);
	settings.boot = boot;
	if (!disk_fixed) {
		attached = path;
		if (!boot.disk) {
			attached[0] = 0;
		}
	}
	screen_up = false;
	atomic_store(&counting, false);
	atomic_store(&state, MACHINE_RUNNING);
	xSemaphoreGive(media_lock);
	service_console_printf(
		"Guest started. Processor %s, Clock %s, hard disk %s.",
		fpu ? "386 with 387" : "386", speed->name,
		attached[0] != '\0' ? attached : "none");
}

static const char* recorded_disc(void) {
	char record[PATH];
	if (!stored(record, "/discs/.inserted")) {
		return NULL;
	}
	FILE* file = fopen(record, "r");
	if (file == NULL) {
		return NULL;
	}
	char path[PATH + 1];
	const size_t length = fread(path, 1, sizeof(path) - 1, file);
	const bool read_ok = !ferror(file);
	(void)fclose(file);
	if (length == 0) {
		return NULL;
	}
	path[length] = '\0';
	path[strcspn(path, "\r\n")] = '\0';
	bool found = false;
	if (read_ok && length < PATH) {
		if (path[0] == '\0') {
			return NULL;
		}
		struct stat details;
		found = strncmp(path, "/discs/", 7) == 0 && stored(inserted, path) &&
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

static void discard_startup(void) {
	psram_give(PSRAM_PREBOOT, pre);
	pre = NULL;
	const SemaphoreHandle_t locks[] = {text_user, text_done, media_lock,
									   fresh_lock, prepared};
	for (size_t i = 0; i < sizeof(locks) / sizeof(locks[0]); i++) {
		if (locks[i] != NULL) {
			vSemaphoreDelete(locks[i]);
		}
	}
	text_user = NULL;
	text_done = NULL;
	media_lock = NULL;
	fresh_lock = NULL;
	prepared = NULL;
	if (events != NULL) {
		vQueueDelete(events);
		events = NULL;
	}
}

const ServiceSystem* guest_start(const GuestConfig* config) {
	static const ServiceSystem system = {.key = key,
										 .mouse = mouse,
										 .describe = describe,
										 .frame_acquire = frame_acquire,
										 .frame_release = frame_release,
										 .status = status,
										 .text = text,
										 .insert = insert,
										 .floppy = request_floppy,
										 .reset = reset};
	media_root = config->storage_root;
	memset(pending, 0, sizeof(pending));
	deferred = false;
	floppy = (Floppy){0};
	floppy_error[0] = 0;
	new_revision();
	if (config->floppy && config->floppy[0]) {
		if (strlen(config->floppy) >= PATH) {
			return NULL;
		}
		(void)snprintf(floppy.source, sizeof(floppy.source), "%s",
					   config->floppy);
		(void)snprintf(floppy.backing, sizeof(floppy.backing), "%s",
					   config->floppy);
		floppy.read_write = true;
	}
	memset(inserted, 0, sizeof(inserted));
	ethernet = config->ethernet;
	leds = config->leds;
	user_led = config->user_led;
	sound_sink = config->sound;
	version = config->version;
	address = config->address;
	keyboard = config->keyboard;
	const ConsoleSettings stored = console_settings();
	settings = (MachineConfig){
		.hold_reset = true,
		.pc = {.mem_size =
				   (long)(config->memory_mb != 0 ? config->memory_mb
												 : BUDGET_GUEST_MEMORY_MB) *
				   1024 * 1024,
			   .vga_mem_size = GUEST_VGA_MEMORY_MB * 1024 * 1024,
			   .width = GUEST_CANVAS_WIDTH,
			   .height = GUEST_CANVAS_HEIGHT,
			   .cpu_gen = 3,
			   .fill_cmos = 1,
			   .bios = config->bios,
			   .vga_bios = config->vga_bios}};
	settings.boot.fpu = stored.fpu;
	settings.boot.clock = machine_speed(stored.speed);
	if (settings.boot.clock == NULL) {
		return NULL;
	}
	if (config->cdrom != NULL && strlen(config->cdrom) >= PATH) {
		return NULL;
	}
	settings.picture = guest_picture();
	if (settings.picture == NULL) {
		discard_startup();
		return NULL;
	}
	pre = psram_take(PSRAM_PREBOOT, sizeof(*pre));
	if (pre == NULL) {
		discard_startup();
		return NULL;
	}
	memset(pre, 0, sizeof(*pre));
	events = xQueueCreate(EVENTS, sizeof(Event));
	text_user = xSemaphoreCreateMutex();
	text_done = xSemaphoreCreateBinary();
	media_lock = xSemaphoreCreateMutex();
	fresh_lock = xSemaphoreCreateMutex();
	prepared = xSemaphoreCreateBinary();
	if (events == NULL || text_user == NULL || text_done == NULL ||
		media_lock == NULL || fresh_lock == NULL || prepared == NULL) {
		discard_startup();
		return NULL;
	}
	startup = config;
	TaskHandle_t task = NULL;
#ifdef CONFIG_IDF_TARGET_LINUX
	const BaseType_t started =
		xTaskCreate(run, "guest", GUEST_STACK, NULL, PRIORITY_GUEST, &task);
#else
	static StaticTask_t control;
	StackType_t* stack = psram_take(PSRAM_GUEST, GUEST_STACK);
	task = stack != NULL ? xTaskCreateStaticPinnedToCore(
							   run, "guest", GUEST_STACK, NULL, PRIORITY_GUEST,
							   stack, &control, CORE_GUEST)
						 : NULL;
	const BaseType_t started = task != NULL ? pdPASS : pdFAIL;
	if (started != pdPASS) {
		psram_give(PSRAM_GUEST, stack);
	}
#endif
	if (started != pdPASS) {
		discard_startup();
		return NULL;
	}
	(void)xSemaphoreTake(prepared, portMAX_DELAY);
	if (!ready) {
		discard_startup();
		return NULL;
	}
	return &system;
}

void guest_picture_shown(void) {
	if (events != NULL) {
		const Event event = {.kind = EVENT_SHOWN};
		(void)xQueueSend(events, &event, 0);
	}
}

Picture* guest_picture(void) {
	if (canvas == NULL) {
		canvas =
			psram_take(PSRAM_CANVAS, GUEST_CANVAS_PIXELS * sizeof(*canvas));
		if (canvas == NULL) {
			return NULL;
		}
		memset(canvas, 0, GUEST_CANVAS_PIXELS * sizeof(*canvas));
		picture_init(&picture, canvas, GUEST_CANVAS_WIDTH);
	}
	return &picture;
}

void guest_splash_start(void) {
	atomic_store(&startup_years, 0);
	splash_left = xSemaphoreCreateBinary();
	if (splash_left != NULL && xTaskCreate(splash, "splash", SPLASH_STACK, NULL,
										   PRIORITY_GUEST, NULL) != pdPASS) {
		vSemaphoreDelete(splash_left);
		splash_left = NULL;
	}
	if (splash_left == NULL) {
		atomic_store(&startup_years, SPLASH_YEARS);
	}
}

void guest_splash_cancel(void) { leave_splash(true); }

unsigned guest_startup_years(void) { return atomic_load(&startup_years); }
