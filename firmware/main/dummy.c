#include "dummy.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "preboot.h"
#include "psram.h"
#include "storage.h"

enum {
	WIDTH = 640,
	HEIGHT = 480,
	KEYS = 128,
	KEY_COLUMNS = 16,
	KEY_SIZE = 32,
	KEY_TOP = 96,
	KEY_LEFT = 64,
	BAR_HEIGHT = 48,
	BUTTONS = 3,
	POINTER = 9,
	BACKGROUND = 0x101410,
	KEY_UP = 0x313431,
	KEY_DOWN = 0x6BB239,
	KEY_LAST = 0xFFFFFF,
	WHITE = 0xFFFFFF,
};

static uint32_t* pixels;
static uint32_t blank;
static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock;
static bool down[KEYS];
static int last_key = -1;
static char cdrom[256];
static int pointer_x = WIDTH / 2;
static int pointer_y = HEIGHT - 80;
static unsigned pointer_buttons;
static int wheel_total;
static unsigned events;
static PrebootMemory* notice;

static void fill(int left, int top, int width, int height, uint32_t colour) {
	for (int y = top < 0 ? 0 : top; y < top + height && y < HEIGHT; y++) {
		for (int x = left < 0 ? 0 : left; x < left + width && x < WIDTH; x++) {
			pixels[y * WIDTH + x] = colour;
		}
	}
}

static void draw(void) {
	static const uint32_t bars[] = {0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00,
									0xFF00FF, 0xFF0000, 0x0000FF, 0x000000};
	const int bar_count = (int)(sizeof(bars) / sizeof(bars[0]));
	fill(0, 0, WIDTH, HEIGHT, BACKGROUND);
	for (int bar = 0; bar < bar_count; bar++) {
		fill(bar * WIDTH / bar_count, 0, WIDTH / bar_count, BAR_HEIGHT,
			 bars[bar]);
	}
	const int sweep = (int)((pdTICKS_TO_MS(xTaskGetTickCount()) / 5) % WIDTH);
	fill(sweep, BAR_HEIGHT + 8, 24, 8, KEY_DOWN);
	for (int key = 0; key < KEYS; key++) {
		const int left = KEY_LEFT + (key % KEY_COLUMNS) * KEY_SIZE;
		const int top = KEY_TOP + (key / KEY_COLUMNS) * KEY_SIZE;
		if (key == last_key) {
			fill(left, top, KEY_SIZE - 2, KEY_SIZE - 2, KEY_LAST);
		}
		fill(left + 2, top + 2, KEY_SIZE - 6, KEY_SIZE - 6,
			 down[key] ? KEY_DOWN : KEY_UP);
	}
	for (int button = 0; button < BUTTONS; button++) {
		fill(KEY_LEFT + button * 56, HEIGHT - 48, 48, 24,
			 (pointer_buttons >> button) & 1U ? KEY_DOWN : KEY_UP);
	}
	fill(KEY_LEFT + BUTTONS * 56 + ((wheel_total % 8) + 8) % 8 * 12,
		 HEIGHT - 48, 8, 24, WHITE);
	fill(pointer_x - POINTER, pointer_y, 2 * POINTER + 1, 1, WHITE);
	fill(pointer_x, pointer_y - POINTER, 1, 2 * POINTER + 1, WHITE);
}

static void key(void* context, int code, bool pressed) {
	(void)context;
	if (code <= 0 || code >= KEYS) {
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	down[code] = pressed;
	last_key = code;
	events++;
	xSemaphoreGive(lock);
	service_console_printf("key %d %s", code, pressed ? "down" : "up");
}

static int clamp(int value, int limit) {
	if (value < 0) {
		return 0;
	}
	return value >= limit ? limit - 1 : value;
}

static void mouse(void* context, int dx, int dy, int wheel, unsigned buttons) {
	(void)context;
	xSemaphoreTake(lock, portMAX_DELAY);
	pointer_x = clamp(pointer_x + dx, WIDTH);
	pointer_y = clamp(pointer_y + dy, HEIGHT);
	wheel_total += wheel;
	const bool report = buttons != pointer_buttons || wheel != 0;
	pointer_buttons = buttons;
	events++;
	const int x = pointer_x;
	const int y = pointer_y;
	xSemaphoreGive(lock);
	if (report) {
		service_console_printf("mouse at %d,%d wheel %d buttons %u", x, y,
							   wheel, buttons);
	}
}

static void describe(void* context) {
	(void)context;
	xSemaphoreTake(lock, portMAX_DELAY);
	const unsigned count = events;
	const int x = pointer_x;
	const int y = pointer_y;
	xSemaphoreGive(lock);
	service_console_printf("Dummy system. %u input events. Pointer at %d,%d.",
						   count, x, y);
}

static bool frame_acquire(void* context, ServiceFrame* frame) {
	(void)context;
	xSemaphoreTake(lock, portMAX_DELAY);
	if (pixels != &blank && notice != NULL) {
		preboot_draw(notice->cells, pixels, PREBOOT_WIDTH);
	} else if (pixels != &blank) {
		draw();
	}
	frame->xrgb8888 = pixels;
	frame->width = pixels == &blank ? 1
				   : notice != NULL ? PREBOOT_WIDTH
									: WIDTH;
	frame->height = pixels == &blank ? 1
					: notice != NULL ? PREBOOT_HEIGHT
									 : HEIGHT;
	frame->stride = frame->width;
	return true;
}

static void frame_release(void* context) {
	(void)context;
	xSemaphoreGive(lock);
}

static size_t status(void* context, char* json, size_t capacity) {
	(void)context;
	xSemaphoreTake(lock, portMAX_DELAY);
	const int length = snprintf(
		json, capacity,
		"{\"name\":\"dummy\",\"events\":%u,\"pointer\":[%d,%d],\"buttons\":%u,"
		"\"cdrom\":\"%s\"}",
		events, pointer_x, pointer_y, pointer_buttons, cdrom);
	xSemaphoreGive(lock);
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

static bool text(void* context, char* screen, size_t capacity, size_t* length) {
	(void)context;
	if (notice != NULL) {
		preboot_text(notice->cells, notice->rows);
		size_t used = 0;
		for (int row = 0; row < PREBOOT_ROWS && used + PREBOOT_LINE < capacity;
			 row++) {
			used += (size_t)snprintf(screen + used, capacity - used, "%s\n",
									 notice->rows[row]);
		}
		*length = used;
		return true;
	}
	const int written = snprintf(screen, capacity, "Dummy system\n");
	*length = written > 0 && (size_t)written < capacity ? (size_t)written : 0;
	return true;
}

static bool insert(void* context, ServiceDrive drive, const char* file,
				   const char* expected) {
	(void)context;
	if (drive == SERVICE_DRIVE_CDROM) {
		const char* root = storage_root();
		const size_t length = root != NULL ? strlen(root) : 0;
		const bool stored =
			file != NULL && root != NULL && strncmp(file, root, length) == 0;
		xSemaphoreTake(lock, portMAX_DELAY);
		if (expected && strcmp(expected, cdrom) != 0) {
			xSemaphoreGive(lock);
			return false;
		}
		(void)snprintf(cdrom, sizeof(cdrom), "%s", stored ? file + length : "");
		xSemaphoreGive(lock);
	}
	service_console_printf(
		"%s: %s", drive == SERVICE_DRIVE_FLOPPY ? "Drive A" : "CD-ROM drive",
		file != NULL ? file : "empty");
	return true;
}

static void reset(void* context) {
	(void)context;
	service_console_printf("The dummy system has nothing to reset.");
}

const ServiceSystem* dummy_system(const char* sentence) {
	static const ServiceSystem system = {.key = key,
										 .mouse = mouse,
										 .describe = describe,
										 .frame_acquire = frame_acquire,
										 .frame_release = frame_release,
										 .status = status,
										 .text = text,
										 .insert = insert,
										 .reset = reset};
	if (lock == NULL) {
		lock = xSemaphoreCreateMutexStatic(&lock_memory);
	}
	if (pixels == NULL) {
		pixels =
			psram_take(PSRAM_CANVAS, (size_t)WIDTH * HEIGHT * sizeof(*pixels));
		if (pixels != NULL) {
			memset(pixels, 0, (size_t)WIDTH * HEIGHT * sizeof(*pixels));
		}
	}
	if (sentence != NULL && notice == NULL) {
		notice = psram_take(PSRAM_PREBOOT, sizeof(*notice));
	}
	if (sentence != NULL && notice != NULL) {
		preboot_notice(notice->cells, sentence);
	}
	if (pixels == NULL) {
		pixels = &blank;
		service_console_printf("Recovery display has no framebuffer memory.");
	}
	return &system;
}
