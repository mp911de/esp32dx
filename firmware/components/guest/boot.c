#include "boot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boot-media.h"
#include "debug-console.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest-media.h"
#include "guest-runtime.h"
#include "priority.h"
#include "sdkconfig.h"
#include "service.h"
#include "storage-io.h"
#include "storage.h"
#include "task-stacks.h"
#ifndef CONFIG_IDF_TARGET_LINUX
#include "esp_expression_with_stack.h"
#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"
#endif

enum {
	REFRESH_MS = 500,
	PREBOOT_X = (GUEST_CANVAS_WIDTH - PREBOOT_WIDTH) / 2,
	PREBOOT_Y = (GUEST_CANVAS_HEIGHT - PREBOOT_HEIGHT) / 2,
};

static char disk_paths[2][GUEST_PATH];
static char* disk_path = disk_paths[0];
static bool disk_fixed;
static const char* version;
static void (*address)(char* url, size_t capacity);
static bool (*keyboard)(void);
static PrebootMemory* preboot;
static atomic_bool visible;
static bool save_failed;
static atomic_bool setup_ready;
static bool painted;

static uint32_t now_ms(void) {
	return (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount());
}

bool boot_init(const GuestConfig* config) {
	version = config->version;
	address = config->address;
	keyboard = config->keyboard;
	preboot = psram_take(PSRAM_PREBOOT, sizeof(*preboot));
	if (preboot == NULL) {
		return false;
	}
	memset(preboot, 0, sizeof(*preboot));
	return true;
}

void boot_discard(void) {
	psram_give(PSRAM_PREBOOT, preboot);
	preboot = NULL;
}

void boot_prepare(const GuestConfig* config) {
	disk_fixed = config->disk != NULL;
	if (disk_fixed) {
		(void)snprintf(disk_path, GUEST_PATH, "%s", config->disk);
	} else if (!guest_active_image(guest.media_root, disk_path)) {
		disk_path[0] = 0;
	}
	guest.settings.boot.disk = disk_path[0] ? disk_path : NULL;
}

bool boot_visible(void) { return visible; }

void boot_draw(void) {
	if (preboot->screen.changed) {
		preboot_cells(&preboot->screen, preboot->cells);
		preboot->screen.changed = false;
		painted = false;
	}
	if (!painted && framebuffer_draw_begin(guest.settings.framebuffer)) {
		preboot_draw(preboot->cells,
					 guest.settings.framebuffer->canvas +
						 (PREBOOT_Y * GUEST_CANVAS_WIDTH) + PREBOOT_X,
					 GUEST_CANVAS_WIDTH);
		framebuffer_draw_end(guest.settings.framebuffer, PREBOOT_X, PREBOOT_Y,
							 PREBOOT_WIDTH, PREBOOT_HEIGHT);
		painted = true;
	}
	TextScreen* request = atomic_exchange(&guest.text_request, NULL);
	if (request != NULL) {
		preboot_text(preboot->cells, preboot->rows);
		memset(request, 0, sizeof(*request));
		for (int row = 0; row < PREBOOT_ROWS; row++) {
			memcpy(request->rows[row], preboot->rows[row], PREBOOT_LINE);
		}
		request->width = PREBOOT_COLUMNS;
		request->height = PREBOOT_ROWS;
		xSemaphoreGive(guest.text_done);
	}
}

static void collect_setup(PrebootSetup* setup) {
	const ConsoleSettings stored = console_settings();
	char url[64] = "No network address";
	char card[48];
	memset(setup, 0, sizeof(*setup));
	setup->fpu = stored.fpu;
#ifdef I386_TIMING
	const MachineSpeed* speed = machine_speed(stored.speed);
	setup->speed = speed != NULL ? speed->name : NULL;
#endif
	setup->countdown_s = stored.countdown_s;
	setup->no_keyboard = keyboard != NULL && !keyboard();
	if (address != NULL) {
		address(url, sizeof(url));
	}
	guest_describe_card(setup, card, sizeof(card));
	(void)snprintf(setup->facts[0][0], PREBOOT_LINE, "%s", url);
	(void)snprintf(setup->facts[0][1], PREBOOT_LINE, "%s", card);
	(void)snprintf(setup->facts[1][0], PREBOOT_LINE, "Firmware %s",
				   version != NULL ? version : "unknown");
	(void)snprintf(
		setup->facts[1][1], PREBOOT_LINE, "Guest RAM %u MB",
		(unsigned)(guest.settings.hardware.mem_size / (1024 * 1024)));
	if (disk_fixed) {
		const char* slash = strrchr(disk_path, '/');
		struct stat details;
		(void)snprintf(setup->images[0].name, PREBOOT_NAME, "%s",
					   slash != NULL ? slash + 1 : disk_path);
		setup->images[0].megabytes =
			stat(disk_path, &details) == 0
				? (uint32_t)(details.st_size / (1024 * 1024))
				: 0U;
		setup->images_count = 1;
		setup->images_total = 1;
		(void)snprintf(setup->active, sizeof(setup->active), "%s",
					   setup->images[0].name);
		(void)snprintf(setup->sentence, sizeof(setup->sentence),
					   "ESP386_DISK fixes the Disk image of this Mac process.");
	} else if (!setup->blocked) {
		guest_choose_image(guest.media_root, setup);
	}
}

static void refresh_setup(void) {
	collect_setup(&preboot->setup);
	preboot_update(&preboot->screen, &preboot->setup);
}

static PrebootSetup pending_setup;

void boot_refresh_task(void* unused) {
	(void)unused;
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(REFRESH_MS));
		if (!boot_visible()) {
			continue;
		}
		if (!atomic_load(&setup_ready)) {
			collect_setup(&pending_setup);
			atomic_store(&setup_ready, true);
		}
		const Event event = {.kind = EVENT_SETUP_READY};
		(void)xQueueSend(guest.events, &event, 0);
	}
}

void boot_apply_setup(void) {
	if (!atomic_load(&setup_ready)) {
		return;
	}
	if (visible) {
		preboot->setup = pending_setup;
		preboot_update(&preboot->screen, &preboot->setup);
	}
	atomic_store(&setup_ready, false);
}

#ifdef CONFIG_IDF_TARGET_LINUX
static esp_err_t put_settings(const ConsoleSettings* value) {
	return console_settings_put(value);
}
#else
static ConsoleSettings saving;
static esp_err_t save_result;

static void save_on_internal_stack(void) {
	save_result = console_settings_put(&saving);
}

static esp_err_t put_settings(const ConsoleSettings* value) {
	SemaphoreHandle_t lock = xSemaphoreCreateMutex();
	void* stack =
		heap_caps_malloc(STACK_SETTINGS, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	esp_err_t result = ESP_ERR_NO_MEM;
	if (lock != NULL && stack != NULL) {
		saving = *value;
		esp_execute_shared_stack_function(lock, stack, STACK_SETTINGS,
										  save_on_internal_stack);
		result = save_result;
	}
	free(stack);
	if (lock != NULL) {
		vSemaphoreDelete(lock);
	}
	return result;
}
#endif

static bool save_selection(const MachineSpeed* speed, bool fpu,
						   const char* image) {
	bool saved = true;
	ConsoleSettings chosen = console_settings();
#ifdef I386_TIMING
	if (chosen.fpu != fpu || strcmp(chosen.speed, speed->name) != 0) {
		chosen.fpu = fpu;
		(void)snprintf(chosen.speed, sizeof(chosen.speed), "%s", speed->name);
		saved = put_settings(&chosen) == ESP_OK;
	}
#else
	(void)speed;
	if (chosen.fpu != fpu) {
		chosen.fpu = fpu;
		saved = put_settings(&chosen) == ESP_OK;
	}
#endif
	if (!disk_fixed && strcmp(preboot->setup.active, image) != 0) {
		saved = storage_choose(image) == 0 && saved;
	}
	return saved;
}

static void boot_machine(void) {
	char image[PREBOOT_NAME];
	const PrebootImage* chosen = preboot_image(&preboot->screen);
	(void)snprintf(image, sizeof(image), "%s",
				   chosen != NULL ? chosen->name : "");
	refresh_setup();
	chosen = preboot_image(&preboot->screen);
	if (strcmp(image, chosen != NULL ? chosen->name : "") != 0 ||
		preboot->setup.blocked) {
		return;
	}
	const MachineSpeed* speed = machine_speed(preboot_speed(&preboot->screen));
	const bool fpu = preboot_fpu(&preboot->screen);
	if (!save_selection(speed, fpu, image)) {
		service_console_printf("The choice could not be saved.");
		if (!save_failed && !preboot->setup.no_keyboard) {
			save_failed = true;
			preboot_say(&preboot->screen,
						"The choice could not be saved. Enter starts the "
						"Guest anyway.");
			return;
		}
	}
	char* path = disk_path == disk_paths[0] ? disk_paths[1] : disk_paths[0];
	MachineBoot boot = {
		.clock = speed, .fpu = fpu, .disk = guest.settings.boot.disk};
	if (!disk_fixed) {
		boot.disk = image[0] && guest_image_path(guest.media_root, path, image)
						? path
						: NULL;
	}
	if (machine_boot(guest.machine, boot) != 0) {
		service_console_printf(
			"Disk image %s cannot be opened. The Guest has no hard disk.",
			boot.disk);
		boot.disk = NULL;
		if (machine_boot(guest.machine, boot) != 0) {
			return;
		}
	}
	guest_media_lock();
	guest.settings.boot = boot;
	if (!disk_fixed) {
		disk_path = path;
		if (!boot.disk) {
			disk_path[0] = 0;
		}
	}
	visible = false;
	atomic_store(&guest.counting, false);
	atomic_store(&guest.state, MACHINE_RUNNING);
	guest_media_unlock();
	service_console_printf(
		"Guest started. Processor %s, Clock %s, hard disk %s.",
		fpu ? "386 with 387" : "386", speed->name,
		disk_path[0] != '\0' ? disk_path : "none");
}

void boot_show(bool reset) {
	collect_setup(&preboot->setup);
	save_failed = false;
	atomic_store(&guest.state, MACHINE_RESET);
	preboot_show(&preboot->screen, &preboot->setup, now_ms());
	const bool skip =
		console_settings().skip_preboot && !preboot->setup.blocked;
	if (reset) {
		service_console_printf("Guest reset. The Pre-boot screen is %s.",
							   skip ? "skipped" : "shown");
	}
	visible = true;
	painted = false;
	if (skip) {
		boot_machine();
	}
}

void boot_key(int code) {
	atomic_fetch_add(&guest.screen_presses, 1U);
	if (preboot_key(&preboot->screen, code) == PREBOOT_START) {
		boot_machine();
	}
}

void boot_tick(void) {
	if (preboot_tick(&preboot->screen, now_ms()) == PREBOOT_START) {
		boot_machine();
	}
	atomic_store(&guest.counting, visible && preboot->screen.counting);
}
