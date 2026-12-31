#include "guest-service.h"

#include <stdio.h>
#include <string.h>

#include "boot-media.h"
#include "debug-console.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest-media.h"
#include "guest-runtime.h"
#include "guest-status.h"
#include "service.h"
#include "text-stream.h"
_Static_assert((int)MEDIA_REVISION == (int)SERVICE_REVISION, "revision size");

enum { TEXT_WAIT_MS = 1000, BLANK_WIDTH = 640, BLANK_HEIGHT = 480 };

static const char* const STATE_NAMES[] = {"running", "stopped", "off",
										  "preboot"};

static void key(void* context, int code, bool down) {
	(void)context;
	const Event event = {.kind = EVENT_KEY,
						 .key = {.code = (int16_t)code, .down = down}};
	xQueueSend(guest.events, &event, portMAX_DELAY);
}

static void mouse(void* context, int dx, int dy, int wheel, unsigned buttons) {
	(void)context;
	const Event event = {.kind = EVENT_MOUSE,
						 .mouse = {.dx = (int16_t)dx,
								   .dy = (int16_t)dy,
								   .wheel = (int16_t)wheel},
						 .buttons = (uint8_t)buttons};
	xQueueSend(guest.events, &event, portMAX_DELAY);
}

bool guest_point(void* context, uint16_t x, uint16_t y) {
	(void)context;
	if (!atomic_load(&guest.takes_points)) {
		return false;
	}
	const Event event = {.kind = EVENT_POINT, .point = {.x = x, .y = y}};
	xQueueSend(guest.events, &event, portMAX_DELAY);
	return true;
}

static bool request_floppy(void* context, const char* file,
						   const char* expected, bool read_write, bool fork,
						   char* receipt) {
	(void)context;
	return guest_request_floppy(file, expected, read_write, fork, receipt);
}

static bool insert(void* context, ServiceDrive drive, const char* file,
				   const char* expected) {
	if (drive == SERVICE_DRIVE_FLOPPY) {
		return request_floppy(context, file, expected, false, false, NULL);
	}
	return drive == SERVICE_DRIVE_CDROM && guest_request_cdrom(file, expected);
}

static void reset(void* context) {
	(void)context;
	const Event event = {.kind = EVENT_RESET};
	xQueueSend(guest.events, &event, portMAX_DELAY);
}

static void describe(void* context) {
	(void)context;
	guest_media_lock();
	const int current = atomic_load(&guest.state);
	guest_media_unlock();
	service_console_printf("Guest: %s", STATE_NAMES[current]);
}

static void write_line(void* context, const char* line) {
	(void)context;
	service_console_printf("%s", line);
}

static void faults(void* context) {
	(void)context;
	machine_faults(guest.machine, write_line, NULL);
}

static bool frame_acquire(void* context, ServiceFrame* frame) {
	(void)context;
	Framebuffer* framebuffer = machine_framebuffer(guest.machine);
	FramebufferView view;
	if (!framebuffer_peek_begin(framebuffer, &view)) {
		return false;
	}
	if (framebuffer_panel_granted(framebuffer)) {
		const FramebufferPanel* panel = &framebuffer->panel;
		*frame = (ServiceFrame){.rgb565 = panel->origin,
								.width = (int)panel->width,
								.height = (int)panel->height,
								.stride = (int)panel->down,
								.across = (int)panel->across};
		return true;
	}
	*frame = view.pixels != NULL ? (ServiceFrame){.rgb565 = view.pixels,
												  .width = (int)view.width,
												  .height = (int)view.height,
												  .stride = (int)view.stride,
												  .across = 1}
								 : (ServiceFrame){.width = BLANK_WIDTH,
												  .height = BLANK_HEIGHT,
												  .stride = BLANK_WIDTH,
												  .across = 1};
	return true;
}

static void frame_release(void* context) {
	(void)context;
	framebuffer_read_end(machine_framebuffer(guest.machine));
}

static const char* reported(const char* path) {
	const char* relative = guest_relative_media(guest.media_root, path);
	return *path && !*relative ? NULL : relative;
}

static size_t status(void* context, char* json, size_t capacity) {
	(void)context;
	const ConsoleSettings stored = console_settings();
	guest_media_lock();
	const GuestMedia media = guest_media_locked();
	const char* disk_path = guest.settings.boot.disk;
	const char* relative =
		disk_path ? guest_relative_media(guest.media_root, disk_path) : "";
	const char* image_name = disk_path ? NULL : "";
	if (strncmp(relative, "/images/", 8) == 0 &&
		guest_image_named(relative + 8)) {
		image_name = relative + 8;
	}
	const ServiceGuestStatus snapshot = {
		.state = STATE_NAMES[atomic_load(&guest.state)],
		.led = atomic_load(&guest.led_lit),
		.accesses = atomic_load(&guest.led_accesses),
		.clock = atomic_load(&guest.clocks),
		.speed = guest.settings.boot.clock->name,
		.fpu = guest.settings.boot.fpu,
		.preboot = !stored.skip_preboot,
		.countdown = stored.countdown_s,
		.counting = atomic_load(&guest.counting),
		.screen_keys = atomic_load(&guest.screen_presses),
		.attached = image_name,
		.cdrom = reported(media.cdrom),
		.revision = media.revision,
		.pending = media.pending,
		.read_write = media.read_write,
		.fork = media.fork,
		.source = reported(media.source),
		.backing = reported(media.backing),
		.error = media.error};
	const size_t length = service_guest_status(&snapshot, json, capacity);
	guest_media_unlock();
	return length;
}

static bool text(void* context, ServiceTextSink send, void* sink) {
	(void)context;
	TextStream* stream = psram_take(PSRAM_TEXT, sizeof(*stream));
	if (!stream) {
		return false;
	}
	if (xSemaphoreTake(guest.text_user, pdMS_TO_TICKS(2 * TEXT_WAIT_MS)) !=
		pdTRUE) {
		psram_give(PSRAM_TEXT, stream);
		return false;
	}
	atomic_store(&guest.text_request, &stream->screen);
	bool served =
		xSemaphoreTake(guest.text_done, pdMS_TO_TICKS(TEXT_WAIT_MS)) == pdTRUE;
	if (!served && atomic_exchange(&guest.text_request, NULL) == NULL) {
		served = xSemaphoreTake(guest.text_done, portMAX_DELAY) == pdTRUE;
	}
	xSemaphoreGive(guest.text_user);
	bool ok = served && stream_text(stream, send, sink);
	psram_give(PSRAM_TEXT, stream);
	return ok;
}

const ServiceSystem* guest_service_start(const GuestConfig* config) {
	static const ServiceSystem system = {.key = key,
										 .mouse = mouse,
										 .describe = describe,
										 .faults = faults,
										 .frame_acquire = frame_acquire,
										 .frame_release = frame_release,
										 .status = status,
										 .text = text,
										 .insert = insert,
										 .floppy = request_floppy,
										 .reset = reset};
	return guest_start(config) ? &system : NULL;
}
