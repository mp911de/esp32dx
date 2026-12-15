#include <stdio.h>
#include <string.h>

#include "boot-media.h"
#include "boot.h"
#include "debug-console.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "guest-media.h"
#include "guest-runtime.h"
#include "led.h"
#include "priority.h"
#include "service.h"
#include "storage-io.h"
#include "storage.h"
#include "task-stacks.h"
#include "text-request.h"
#ifndef CONFIG_IDF_TARGET_LINUX
#include "freertos/idf_additions.h"
#endif

enum {
	EVENTS = 128,
	KEY_GAP_US = 10000,
	LOAD_REPORT_US = 1000000,
	STOPPED_POLL_MS = 20,
	KEYS = 256,
};

GuestRuntime guest;
static GuestPort* network;
static void (*leds)(unsigned ps2_leds);
static void (*user_led)(bool lit);
static void (*sound_sink)(const int16_t* stereo, size_t frames);
static Bridge* bridge;
static SemaphoreHandle_t prepared;
static bool ready;
static uint8_t guest_keys[KEYS / 8];
static uint8_t screen_keys[KEYS / 8];

static void redraw(void* unused, int x, int y, int width, int height) {
	(void)unused;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static void light(void) {
	static unsigned shown;
	const unsigned guest_leds = machine_leds(guest.machine);
	if (leds != NULL && guest_leds != shown) {
		shown = guest_leds;
		leds(guest_leds);
	}
}

static void blink(TimerHandle_t timer) {
	(void)timer;
	static LedMemory memory;
	const bool lit =
		led_tick(&memory, atomic_load(&guest.state) == MACHINE_RUNNING,
				 storage_accessed());
	atomic_store(&guest.led_lit, lit);
	atomic_store(&guest.led_accesses, memory.accesses);
	if (user_led != NULL) {
		user_led(lit);
	}
}

static void draw(void) {
	if (boot_visible()) {
		boot_draw();
		return;
	}
	machine_draw(guest.machine);
	if (guest_serve_text_request(guest.machine, &guest.text_request)) {
		xSemaphoreGive(guest.text_done);
	}
}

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
	if (!boot_visible()) {
		hold(guest_keys, code, down);
		machine_key(guest.machine, down, code);
		return;
	}
	if (!down || held(guest_keys, code)) {
		hold(guest_keys, code, down);
	} else {
		hold(screen_keys, code, true);
		boot_key(code);
	}
}

static void apply(const Event* event) {
	switch ((EventKind)event->kind) {
		case EVENT_KEY:
			press(event->key.code, event->key.down);
			break;
		case EVENT_MOUSE:
			machine_mouse(guest.machine, event->mouse.dx, event->mouse.dy,
						  event->mouse.wheel, event->buttons);
			break;
		case EVENT_RESET:
			boot_show(true);
			break;
		case EVENT_SETUP_READY:
			boot_apply_setup();
			break;
		case EVENT_FLOPPY:
			guest_change_floppy();
			break;
		case EVENT_CDROM:
			guest_change_cdrom();
			break;
	}
}

static int receive_frame(void* context, const uint8_t* frame, size_t size,
						 uint64_t time_us) {
	return guest_port_receive(context, frame, size, time_us);
}

static void sound(void) {
	static int16_t block[MACHINE_SOUND_FRAMES * 2];
	while (machine_claim_guest_audio_block(guest.machine)) {
		machine_sound(guest.machine, block, MACHINE_SOUND_FRAMES);
		service_sound_write(block, MACHINE_SOUND_FRAMES);
		if (sound_sink != NULL) {
			sound_sink(block, MACHINE_SOUND_FRAMES);
		}
	}
}

static bool prepare(const GuestConfig* config) {
	boot_prepare(config);
	guest_media_prepare(config);
	TaskHandle_t worker = NULL;
	if (xTaskCreatePinnedToCore(boot_refresh_task, "boot refresh", STACK_FACTS,
								NULL, PRIORITY_GUEST, &worker,
								CORE_DEVICES) != pdPASS) {
		return false;
	}
	guest.machine = machine_new(&guest.settings, redraw, NULL,
								guest.settings.framebuffer->canvas);
	if (guest.machine == NULL) {
		vTaskDelete(worker);
		return false;
	}
	network = machine_network_port(guest.machine,
								   bridge != NULL ? bridge_guest_send : NULL,
								   bridge, config->base_mac);
	guest_media_started(config);
	static StaticTimer_t ticker;
	(void)xTimerStart(xTimerCreateStatic("led", pdMS_TO_TICKS(LED_TICK_MS),
										 pdTRUE, NULL, blink, &ticker),
					  portMAX_DELAY);
	return true;
}

static void report_load(uint64_t* since_us, MachineLoad* since,
						uint64_t* frontend_us) {
	const uint64_t now_us = machine_clock_us();
	if (now_us - *since_us < LOAD_REPORT_US) {
		return;
	}
	const MachineLoad load = machine_load(guest.machine);
	const uint64_t wall = now_us - *since_us;
	const uint64_t clocks =
		load.clocks >= since->clocks ? load.clocks - since->clocks : 0;
	ESP_LOGI(
		"guest",
		"Load: %llu kHz achieved, CPU slices %llu%%, picture %llu%%, "
		"front end %llu%% of %llu ms",
		(unsigned long long)(clocks * 1000 / wall),
		(unsigned long long)((load.slice_us - since->slice_us) * 100 / wall),
		(unsigned long long)((load.draw_us - since->draw_us) * 100 / wall),
		(unsigned long long)(*frontend_us * 100 / wall),
		(unsigned long long)(wall / 1000));
	extern uint64_t profile_wait_us, profile_waits, profile_slices,
		profile_reads, profile_read_bytes, profile_read_us;
	extern void profile_report(void);
	uint64_t guest_us = 0;
	(void)machine_guest_us(&guest_us);
	printf(
		"PROF guest=%llu t=%llu slices=%llu waits=%llu wait_ms=%llu reads=%llu "
		"read_kb=%llu read_ms=%llu\n",
		(unsigned long long)(guest_us / 1000),
		(unsigned long long)(now_us / 1000), (unsigned long long)profile_slices,
		(unsigned long long)profile_waits,
		(unsigned long long)(profile_wait_us / 1000),
		(unsigned long long)profile_reads,
		(unsigned long long)(profile_read_bytes / 1024),
		(unsigned long long)(profile_read_us / 1000));
	profile_wait_us = profile_waits = profile_slices = profile_reads =
		profile_read_bytes = profile_read_us = 0;
	profile_report();
	*since_us = now_us;
	*since = load;
	*frontend_us = 0;
}

static void run(void* config) {
	void (*before_boot)(void) = ((const GuestConfig*)config)->before_boot;
	ready = prepare(config);
	xSemaphoreGive(prepared);
	if (!ready) {
		vTaskDelete(NULL);
	}
	if (before_boot) {
		before_boot();
	}
	bool storage_lost = false;
	uint64_t key_due_us = 0;
	uint64_t load_since_us = machine_clock_us();
	MachineLoad load_since = {0};
	uint64_t frontend_us = 0;
	boot_show(false);
	for (;;) {
		guest_media_poll();
		Event event;
		while (machine_clock_us() >= key_due_us &&
			   xQueueReceive(guest.events, &event, 0) == pdTRUE) {
			apply(&event);
			if (event.kind == EVENT_KEY) {
				key_due_us = machine_clock_us() + KEY_GAP_US;
			}
		}
		if (bridge != NULL) {
			bridge_deliver_to_guest(bridge, receive_frame, network);
		}
		if (boot_visible()) {
			boot_tick();
			draw();
			Event next;
			(void)xQueuePeek(guest.events, &next,
							 pdMS_TO_TICKS(STOPPED_POLL_MS));
			continue;
		}
		if (!storage_available()) {
			atomic_store(&guest.state, MACHINE_STOPPED);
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
		const MachineState before = (MachineState)atomic_load(&guest.state);
		const MachineState now = machine_step(guest.machine);
		atomic_store(&guest.clocks, machine_load(guest.machine).clocks);
		if (now == MACHINE_RESET) {
			boot_show(true);
			continue;
		}
		const uint64_t frontend = machine_clock_us();
		draw();
		atomic_store(&guest.state, now);
		if (now == MACHINE_RUNNING) {
			sound();
		}
		light();
		frontend_us += machine_clock_us() - frontend;
		report_load(&load_since_us, &load_since, &frontend_us);
		const MachineStop* stop = machine_stop(guest.machine);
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

static void discard_startup(void) {
	boot_discard();
	guest_media_discard();
	const SemaphoreHandle_t locks[] = {guest.text_user, guest.text_done,
									   prepared};
	for (size_t i = 0; i < sizeof(locks) / sizeof(locks[0]); i++) {
		if (locks[i] != NULL) {
			vSemaphoreDelete(locks[i]);
		}
	}
	guest.text_user = NULL;
	guest.text_done = NULL;

	prepared = NULL;
	if (guest.events != NULL) {
		vQueueDelete(guest.events);
		guest.events = NULL;
	}
}

bool guest_start(const GuestConfig* config) {
	if ((config->disk && strlen(config->disk) >= GUEST_PATH) ||
		(config->floppy && strlen(config->floppy) >= GUEST_PATH) ||
		(config->cdrom && strlen(config->cdrom) >= GUEST_PATH)) {
		return false;
	}
	guest.media_root = config->storage_root;
	bridge = config->bridge;
	leds = config->leds;
	user_led = config->user_led;
	sound_sink = config->sound;
	const ConsoleSettings stored = console_settings();
	guest.settings = (MachineConfig){
		.hold_reset = true,
		.hardware = {.mem_size = (long)BUDGET_GUEST_MEMORY_MB * 1024 * 1024,
					 .vga_mem_size = GUEST_VGA_MEMORY_MB * 1024 * 1024,
					 .width = GUEST_CANVAS_WIDTH,
					 .height = GUEST_CANVAS_HEIGHT,
					 .cpu_gen = 3,
					 .fill_cmos = 1,
					 .bios = config->bios,
					 .vga_bios = config->vga_bios}};
	guest.settings.boot.fpu = stored.fpu;
#ifdef I386_TIMING
	guest.settings.boot.clock = machine_speed(stored.speed);
	if (guest.settings.boot.clock == NULL) {
		return false;
	}
#else
	guest.settings.boot.clock = machine_speed("default");
#endif
	guest.settings.framebuffer = config->framebuffer;
	if (guest.settings.framebuffer == NULL) {
		discard_startup();
		return false;
	}
	if (!boot_init(config) || !guest_media_init(config)) {
		discard_startup();
		return false;
	}
	guest.events = xQueueCreate(EVENTS, sizeof(Event));
	guest.text_user = xSemaphoreCreateMutex();
	guest.text_done = xSemaphoreCreateBinary();
	prepared = xSemaphoreCreateBinary();
	if (guest.events == NULL || guest.text_user == NULL ||
		guest.text_done == NULL || prepared == NULL) {
		discard_startup();
		return false;
	}
	TaskHandle_t task = NULL;
#ifdef CONFIG_IDF_TARGET_LINUX
	const BaseType_t started = xTaskCreate(
		run, "guest", GUEST_STACK, (void*)config, PRIORITY_GUEST, &task);
#else
	static StaticTask_t control;
	StackType_t* stack = psram_take(PSRAM_GUEST, GUEST_STACK);
	task = stack != NULL ? xTaskCreateStaticPinnedToCore(
							   run, "guest", GUEST_STACK, (void*)config,
							   PRIORITY_GUEST, stack, &control, CORE_GUEST)
						 : NULL;
	const BaseType_t started = task != NULL ? pdPASS : pdFAIL;
	if (started != pdPASS) {
		psram_give(PSRAM_GUEST, stack);
	}
#endif
	if (started != pdPASS) {
		discard_startup();
		return false;
	}
	(void)xSemaphoreTake(prepared, portMAX_DELAY);
	if (!ready) {
		discard_startup();
		return false;
	}
	return true;
}
