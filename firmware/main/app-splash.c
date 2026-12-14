#include "app-splash.h"

#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "guest.h"
#include "preboot.h"
#include "priority.h"
#include "splash.h"
#include "task-stacks.h"

enum {
	SPLASH_POLL_MS = 20,
	PREBOOT_X = (GUEST_CANVAS_WIDTH - PREBOOT_WIDTH) / 2,
	PREBOOT_Y = (GUEST_CANVAS_HEIGHT - PREBOOT_HEIGHT) / 2,
};

static SemaphoreHandle_t splash_left;
static atomic_bool splash_finished;
static atomic_bool splash_blank;
static atomic_uint startup_years = SPLASH_YEARS;

static uint32_t now_ms(void) {
	return (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount());
}

static void splash(void* context) {
	Framebuffer* framebuffer = context;
	const uint32_t started = now_ms();
	unsigned shown = SPLASH_YEARS + 1;
	while (!atomic_load(&splash_blank)) {
		const bool finished = atomic_load(&splash_finished);
		const unsigned years = splash_years(now_ms() - started, finished);
		if (years != shown && framebuffer_draw_begin(framebuffer)) {
			splash_draw(years,
						framebuffer->canvas + (PREBOOT_Y * GUEST_CANVAS_WIDTH) +
							PREBOOT_X,
						GUEST_CANVAS_WIDTH);
			framebuffer_draw_end(framebuffer, PREBOOT_X, PREBOOT_Y,
								 PREBOOT_WIDTH, PREBOOT_HEIGHT);
			shown = years;
			atomic_store(&startup_years, years);
		}
		if (finished && shown == years) {
			vTaskDelay(pdMS_TO_TICKS(SPLASH_HOLD_MS));
			break;
		}
		vTaskDelay(pdMS_TO_TICKS(SPLASH_POLL_MS));
	}
	while (atomic_load(&splash_blank) && !framebuffer_draw_begin(framebuffer)) {
		vTaskDelay(1);
	}
	if (atomic_load(&splash_blank)) {
		framebuffer_draw_end(framebuffer, 0, 0, 0, 0);
	}
	atomic_store(&startup_years, SPLASH_YEARS);
	xSemaphoreGive(splash_left);
	vTaskDelete(NULL);
}

static __attribute__((noinline)) void leave_splash(bool blank) {
	if (splash_left == NULL) {
		return;
	}
	atomic_store(blank ? &splash_blank : &splash_finished, true);
	xSemaphoreTake(splash_left, portMAX_DELAY);
	vSemaphoreDelete(splash_left);
	splash_left = NULL;
}

void app_splash_start(Framebuffer* framebuffer) {
	atomic_store(&startup_years, 0);
	splash_left = xSemaphoreCreateBinary();
	if (splash_left != NULL &&
		xTaskCreatePinnedToCore(splash, "splash", STACK_SPLASH, framebuffer,
								PRIORITY_GUEST, NULL, CORE_DEVICES) != pdPASS) {
		vSemaphoreDelete(splash_left);
		splash_left = NULL;
	}
	if (splash_left == NULL) {
		atomic_store(&startup_years, SPLASH_YEARS);
	}
}

void app_splash_cancel(void) { leave_splash(true); }

void app_splash_finish(void) { leave_splash(false); }

unsigned app_splash_years(void) { return atomic_load(&startup_years); }
