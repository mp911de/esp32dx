#include "recovery.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "preboot.h"
#include "psram.h"

static const char* recovery_reason;

static void print_recovery_reason(void* context) {
	(void)context;
	service_console_printf("%s", recovery_reason);
}

static bool capture_recovery_text(void* context, ServiceTextSink send,
								  void* sink) {
	(void)context;
	return send(sink, recovery_reason, strlen(recovery_reason)) &&
		   send(sink, "\n", 1);
}

static size_t status(void* context, char* json, size_t capacity) {
	(void)context;
	const int written = snprintf(json, capacity, "{\"name\":\"recovery\"}");
	return written > 0 && (size_t)written < capacity ? (size_t)written : 0;
}

static bool frame_acquire(void* context, ServiceFrame* frame) {
	FramebufferView view;
	if (context == NULL || !framebuffer_peek_begin(context, &view)) {
		return false;
	}
	*frame = (ServiceFrame){view.pixels, (int)view.width, (int)view.height,
							(int)view.stride, 1};
	return true;
}

static void frame_release(void* context) { framebuffer_read_end(context); }

static void ignore_key(void* context, int code, bool down) {
	(void)context;
	(void)code;
	(void)down;
}

static void ignore_mouse(void* context, int dx, int dy, int wheel,
						 unsigned buttons) {
	(void)context;
	(void)dx;
	(void)dy;
	(void)wheel;
	(void)buttons;
}

const ServiceSystem* recovery_system(Framebuffer* framebuffer, bool safe,
									 const char* failure) {
	static ServiceSystem system = {.key = ignore_key,
								   .mouse = ignore_mouse,
								   .describe = print_recovery_reason,
								   .frame_acquire = frame_acquire,
								   .frame_release = frame_release,
								   .status = status,
								   .text = capture_recovery_text};
	if (failure) {
		recovery_reason = failure;
		system.context = framebuffer;
		return &system;
	}
	recovery_reason =
		safe
			? "Safe mode is on. Type safe off in the Debug console and restart."
			: "Guest could not start. Recovery console remains available.";
	PrebootCells* cells =
		framebuffer ? psram_take(PSRAM_PREBOOT, sizeof(*cells)) : NULL;
	if (cells != NULL) {
		preboot_notice(*cells, recovery_reason);
		while (!framebuffer_draw_begin(framebuffer)) {
			vTaskDelay(1);
		}
		preboot_draw(*cells, framebuffer->canvas, framebuffer->stride);
		framebuffer_draw_end(framebuffer, 0, 0, PREBOOT_WIDTH, PREBOOT_HEIGHT);
		psram_give(PSRAM_PREBOOT, cells);
		system.context = framebuffer;
	} else {
		service_console_printf("Recovery display unavailable.");
	}
	return &system;
}
