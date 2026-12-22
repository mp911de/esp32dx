#include "app-splash.h"

#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest.h"
#include "port-display.h"
#include "preboot.h"
#include "splash.h"

enum {
	PREBOOT_X = (GUEST_CANVAS_WIDTH - PREBOOT_WIDTH) / 2,
	PREBOOT_Y = (GUEST_CANVAS_HEIGHT - PREBOOT_HEIGHT) / 2,
};

typedef enum {
	SPLASH_OFF,
	SPLASH_RUNNING,
	SPLASH_FINISH,
	SPLASH_CANCEL
} SplashState;

static _Atomic SplashState state;
static atomic_bool init_done;
static uint32_t started;
static atomic_uint startup_years = SPLASH_YEARS;

static uint32_t now_ms(void) {
	return (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount());
}

static bool splash(Framebuffer* framebuffer) {
	static unsigned shown = SPLASH_YEARS + 1;
	const uint32_t elapsed = now_ms() - started;
	SplashState request = atomic_load(&state);
	if (request == SPLASH_FINISH && !atomic_load(&init_done)) {
		request = SPLASH_RUNNING;
	}
	const unsigned years = splash_years(elapsed, request == SPLASH_FINISH);
	if (request == SPLASH_RUNNING && years == shown) {
		return true;
	}
	if (!framebuffer_draw_begin(framebuffer)) {
		return true;
	}
	if (request == SPLASH_CANCEL) {
		framebuffer_draw_end(framebuffer, 0, 0, 0, 0);
		atomic_store(&startup_years, SPLASH_YEARS);
	} else {
		splash_draw(
			years,
			framebuffer->canvas + PREBOOT_Y * framebuffer->stride + PREBOOT_X,
			framebuffer->stride);
		framebuffer_draw_end(framebuffer, PREBOOT_X, PREBOOT_Y, PREBOOT_WIDTH,
							 PREBOOT_HEIGHT);
		shown = years;
		atomic_store(&startup_years, years);
	}
	if (request == SPLASH_RUNNING) {
		return true;
	}
	atomic_store(&state, SPLASH_OFF);
	return false;
}

static void leave_splash(SplashState request) {
	if (atomic_load(&state) == SPLASH_OFF) {
		return;
	}
	atomic_store(&state, request);
	while (atomic_load(&state) != SPLASH_OFF) {
		vTaskDelay(1);
	}
}

void app_splash_start(void) {
	started = now_ms();
	atomic_store(&startup_years, 0);
	atomic_store(&state, SPLASH_RUNNING);
	display_port_animate(splash);
}

void app_splash_cancel(void) { leave_splash(SPLASH_CANCEL); }

void app_splash_init_done(void) { atomic_store(&init_done, true); }

void app_splash_finish(void) { leave_splash(SPLASH_FINISH); }

unsigned app_splash_years(void) { return atomic_load(&startup_years); }
