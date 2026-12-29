#include <stdio.h>
#include <string.h>

#include "boot-media.h"
#include "boot.h"
#include "capture.h"
#include "debug-console.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "guest-input.h"
#include "guest-media.h"
#include "guest-runtime.h"
#include "led.h"
#include "priority.h"
#include "service.h"
#include "storage-io.h"
#include "storage.h"
#include "text-request.h"
#ifndef CONFIG_IDF_TARGET_LINUX
#include "freertos/idf_additions.h"
#endif

enum {
	EVENTS = 128,
	KEY_GAP_US = 10000,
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
static bool disk_failed;
static const char* stage;

const char* guest_start_error(void) { return stage; }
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

static void draw(bool stopped) {
	if (boot_visible()) {
		boot_draw();
		return;
	}
	if (!stopped) {
		machine_draw(guest.machine);
	}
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

static void restart(void) {
	service_input_stop("The Guest was reset.");
	boot_show(true);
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
		case EVENT_POINT:
			machine_point(guest.machine, event->point.x, event->point.y);
			break;
		case EVENT_RESET:
			if (disk_failed) {
				service_console_printf(
					"The Guest stays stopped after a disk failure. Switch the "
					"Device off and on.");
			} else {
				restart();
			}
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

void guest_finish_audio(int16_t* stereo, size_t frames) {
	machine_mix_synthesizers(guest.machine, stereo, frames);
	service_sound_write(stereo, frames);
#if CONFIG_ESP386_AUDIO_RECORDING
	sound_capture_write(stereo, frames);
#endif
}

static void distribute_audio(void) {
	static int16_t block[MACHINE_SOUND_FRAMES * 2];
	while (machine_claim_guest_audio_block(guest.machine)) {
		machine_mix_audio(guest.machine, block, MACHINE_SOUND_FRAMES);
		if (sound_sink != NULL) {
			sound_sink(block, MACHINE_SOUND_FRAMES);
		} else {
			guest_finish_audio(block, MACHINE_SOUND_FRAMES);
		}
	}
}

static bool prepare(const GuestConfig* config) {
	boot_prepare(config);
	guest_media_prepare(config);
	guest.machine = machine_new(&guest.settings, redraw, NULL,
								guest.settings.framebuffer->canvas);
	if (guest.machine == NULL) {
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

static void run(void* config) {
	const GuestConfig* options = config;
	void (*before_boot)(void) = options->before_boot;
	void (*cpu_abort)(Framebuffer*, uint32_t, uint32_t) = options->cpu_abort;
	void (*lost)(Framebuffer*, const char*) = options->storage_lost;
	void (*failed)(Framebuffer*, const char*) = options->disk_failed;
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
	boot_show(false);
	for (;;) {
		guest_media_poll();
		guest_input_step();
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
			atomic_store(&guest.takes_points, false);
			storage_lost = false;
			boot_tick();
			draw(false);
			Event next;
			(void)xQueuePeek(guest.events, &next,
							 pdMS_TO_TICKS(STOPPED_POLL_MS));
			continue;
		}
		if (!disk_failed && !storage_available()) {
			atomic_store(&guest.state, MACHINE_STOPPED);
			if (!storage_lost) {
				service_console_printf(
					"Guest paused because storage is unavailable. Reinsert the "
					"SD card and reboot.");
				storage_lost = true;
				if (lost) {
					lost(guest.settings.framebuffer, guest.settings.boot.disk);
				}
			}
			draw(lost != NULL);
			vTaskDelay(pdMS_TO_TICKS(STOPPED_POLL_MS));
			continue;
		}
		const MachineState before = (MachineState)atomic_load(&guest.state);
		const MachineState now = machine_step(guest.machine);
		atomic_store(&guest.clocks, machine_clocks(guest.machine));
		atomic_store(&guest.takes_points, machine_takes_points(guest.machine));
		if (now == MACHINE_RESET) {
			restart();
			continue;
		}
		const MachineStop* stop = machine_stop(guest.machine);
		disk_failed = stop != NULL && stop->disk;
		draw((cpu_abort || disk_failed) && now == MACHINE_STOPPED);
		atomic_store(&guest.state, now);
		if (now == MACHINE_RUNNING) {
			distribute_audio();
		}
		light();
		if (now != before && stop != NULL && stop->disk) {
			if (failed) {
				failed(guest.settings.framebuffer, stop->reason);
			}
			service_console_printf("Guest stopped: %s.", stop->reason);
		} else if (now != before && stop != NULL) {
			if (cpu_abort) {
				cpu_abort(guest.settings.framebuffer, stop->cs, stop->ip);
			}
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

static void announce(const char* version, const char* variant) {
	enum { WHITE = 0x0F, GREEN = 0x02, DARK_GREY = 0x08, GREY = 0x07 };
	char rest[MACHINE_BANNER_CELLS - sizeof("ESP386DX\r\n")];
	(void)snprintf(rest, sizeof(rest), " (version %s %s)",
				   version != NULL ? version : "unknown", variant);
	const struct {
		uint8_t colour;
		const char* text;
	} parts[] = {{WHITE, "ESP"},
				 {GREEN, "386"},
				 {DARK_GREY, "DX"},
				 {GREY, rest},
				 {GREY, "\r\n"}};
	uint16_t cells[MACHINE_BANNER_CELLS];
	size_t count = 0;
	for (size_t part = 0; part < sizeof(parts) / sizeof(parts[0]); part++) {
		for (const char* at = parts[part].text; *at; at++) {
			cells[count++] =
				(uint16_t)((uint8_t)*at | (parts[part].colour << 8));
		}
	}
	machine_rom_banner(cells, count);
}

bool guest_start(const GuestConfig* config) {
	stage = "Guest configuration";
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
	announce(config->version, config->variant);
	const ConsoleSettings stored = console_settings();
	guest.settings = (MachineConfig){
		.hold_reset = true,
		.hardware = {.mem_size = (long)BUDGET_GUEST_MEMORY_MB * 1024 * 1024,
					 .vga_mem_size = GUEST_VGA_MEMORY_MB * 1024 * 1024,
					 .width = GUEST_CANVAS_WIDTH,
					 .height = GUEST_CANVAS_HEIGHT,
					 .text_rows = config->text_rows,
					 .cpu_gen = 3,
					 .fill_cmos = 1,
					 .sound = machine_sound_card(),
					 .bios = config->bios,
					 .vga_bios = config->vga_bios}};
	guest.settings.boot.fpu = stored.fpu;
	guest.settings.boot.clock = machine_speed("default");
	stage = "Drawing canvas";
	guest.settings.framebuffer = config->framebuffer;
	if (guest.settings.framebuffer == NULL) {
		discard_startup();
		return false;
	}
	stage = "Pre-boot SD worker";
	if (!boot_init(config)) {
		discard_startup();
		return false;
	}
	stage = "Media lock";
	if (!guest_media_init(config)) {
		discard_startup();
		return false;
	}
	stage = "Guest event queue or locks";
	guest.events = xQueueCreate(EVENTS, sizeof(Event));
	guest.text_user = xSemaphoreCreateMutex();
	guest.text_done = xSemaphoreCreateBinary();
	prepared = xSemaphoreCreateBinary();
	if (guest.events == NULL || guest.text_user == NULL ||
		guest.text_done == NULL || prepared == NULL) {
		discard_startup();
		return false;
	}
	stage = "Guest task";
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
		if (!stack) {
			stage = "Guest task stack";
		}
		psram_give(PSRAM_GUEST, stack);
	}
#endif
	if (started != pdPASS) {
		discard_startup();
		return false;
	}
	(void)xSemaphoreTake(prepared, portMAX_DELAY);
	if (!ready) {
		stage = "Machine construction";
		discard_startup();
		return false;
	}
	return true;
}
