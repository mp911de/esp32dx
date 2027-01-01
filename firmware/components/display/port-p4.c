#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "controls-overlay.h"
#include "debug-console.h"
#include "display-ppa.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fps-overlay.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "output.h"
#include "palette.h"
#include "picture-draw.h"
#include "picture-move.h"
#include "port-display.h"
#include "priority.h"
#include "psram.h"
#include "task-stacks.h"

enum {
	IDLE_MS = 16,
	OVERLAY_US = 1500000,
	BRIGHTNESS_DELAY_US = 200000,
	OVERLAY_LEVEL = 0xff,
	OVERLAY_MUTED = 0x100,
	OVERLAY_KIND_SHIFT = 12,
	OVERLAY_SERIAL = 0x10000,
	LOAN_WAIT_MS = 500
};

enum { LOAN_NONE, LOAN_ASKED, LOAN_GIVEN, LOAN_MOVING };

static const char* const tag = "display";
static DisplayOutput screen;
static Framebuffer* source;
static SemaphoreHandle_t published;
static TaskHandle_t display_task;
static DisplayAnimation* _Atomic animation;
static _Atomic uint32_t controls_request;
static ControlsOverlay controls;
static uint32_t controls_seen;
static _Atomic uint32_t shown_picture;

static unsigned int front_shown;

static atomic_int loan;
static uint16_t* lent;

static void framebuffer_published(void* context) {
	(void)context;
	xSemaphoreGive(published);
}

static uint16_t* borrow_hidden_frame(void) {
	int none = LOAN_NONE;
	return framebuffer_panel_granted(source) &&
				   atomic_compare_exchange_strong(&loan, &none, LOAN_MOVING)
			   ? screen.frames[1U - front_shown]
			   : NULL;
}

static void give_back_hidden_frame(void) { atomic_store(&loan, LOAN_NONE); }

static void* lend_hidden_frame(size_t* bytes) {
	int none = LOAN_NONE;
	while (!atomic_compare_exchange_weak(&loan, &none, LOAN_ASKED)) {
		none = LOAN_NONE;
		vTaskDelay(1);
	}
	xSemaphoreGive(published);
	for (int waited = 0; waited < LOAN_WAIT_MS; waited++) {
		if (atomic_load(&loan) == LOAN_GIVEN) {
			break;
		}
		vTaskDelay(pdMS_TO_TICKS(1));
	}
	int asked = LOAN_ASKED;
	if (atomic_compare_exchange_strong(&loan, &asked, LOAN_NONE)) {
		return NULL;
	}
	*bytes = screen.frame_bytes;
	return lent;
}

static void take_back_hidden_frame(void) {
	(void)esp_cache_msync(lent, screen.frame_bytes,
						  ESP_CACHE_MSYNC_FLAG_DIR_C2M);
	atomic_store(&loan, LOAN_NONE);
}

static void request_controls(const ControlsOverlay* bar) {
	const uint32_t shape = (bar->level & OVERLAY_LEVEL) |
						   (bar->muted ? OVERLAY_MUTED : 0U) |
						   ((uint32_t)bar->kind << OVERLAY_KIND_SHIFT);
	uint32_t old = atomic_load(&controls_request);
	while (!atomic_compare_exchange_weak(
		&controls_request, &old,
		((old & ~(OVERLAY_SERIAL - 1U)) + OVERLAY_SERIAL) | shape)) {
	}
}

void display_show_eject(void) {
	request_controls(&(ControlsOverlay){.kind = CONTROL_EJECT});
}

DisplayTouch display_port_touch(void) {
	return display_task != NULL
			   ? (DisplayTouch){screen.touch_address, screen.size}
			   : (DisplayTouch){0};
}

uint8_t display_port_text_rows(void) { return screen.text_rows; }

bool display_touch_placement(DisplayPlacement* placement) {
	const uint32_t picture = atomic_load(&shown_picture);
	if (!picture) {
		return false;
	}
	const DisplaySize size = {picture >> 16, picture & UINT16_MAX};
	if (placement->picture.width == size.width &&
		placement->picture.height == size.height) {
		return true;
	}
	return display_place(size, screen.size, screen.rotation, placement);
}

void display_show_brightness(void) {
	request_controls(
		&(ControlsOverlay){.kind = CONTROL_BRIGHTNESS,
						   .level = console_settings().levels.brightness});
}

void display_show_volume(void) {
	const Levels levels = console_settings().levels;
	request_controls(&(ControlsOverlay){
		.kind = CONTROL_VOLUME, .level = levels.volume, .muted = levels.muted});
}

static void update_backlight(void) {
	static unsigned int applied;
	const unsigned int level = console_settings().levels.brightness;
	if (!screen.has_backlight || level == applied) {
		return;
	}
	const esp_err_t result = display_output_set_brightness(level);
	if (result == ESP_OK) {
		applied = level;
	} else {
		ESP_LOGE(tag, "Backlight level %u failed: %s", level,
				 esp_err_to_name(result));
	}
}

static void apply_pending_brightness(uint32_t presented) {
	static uint32_t applied_request;
	static int64_t waiting_since;
	const int64_t now = esp_timer_get_time();
	const uint32_t request = atomic_load(&controls_request);
	if (request == applied_request) {
		waiting_since = 0;
		return;
	}
	if (waiting_since == 0) {
		waiting_since = now;
	}
	if (request != presented && now - waiting_since < BRIGHTNESS_DELAY_US) {
		return;
	}
	waiting_since = 0;
	applied_request = request;
	update_backlight();
}

void display_port_animate(DisplayAnimation* animate) {
	atomic_store(&animation, animate);
	xSemaphoreGive(published);
}

static bool controls_changed(void) {
	static int64_t hide_at;
	const int64_t now = esp_timer_get_time();
	const uint32_t request = atomic_load(&controls_request);
	if (request != controls_seen) {
		controls_seen = request;
		const ControlsOverlay wanted = {
			.kind = (ControlKind)((request & (OVERLAY_SERIAL - 1U)) >>
								  OVERLAY_KIND_SHIFT),
			.level = request & OVERLAY_LEVEL,
			.muted = (request & OVERLAY_MUTED) != 0};
		if (wanted.kind != CONTROL_BRIGHTNESS || screen.has_backlight) {
			controls = wanted;
			hide_at = now + OVERLAY_US;
			return true;
		}
	}
	if (controls.kind == CONTROL_HIDDEN || now < hide_at) {
		return false;
	}
	controls.kind = CONTROL_HIDDEN;
	return true;
}

typedef struct {
	DisplayPlacement placement;
	uint32_t picture;
	uint32_t controls;
	ControlKind bar;
	const uint16_t* pixels;
} DrawnFrame;

static bool bar_covers(ControlKind bar, ControlKind drawn) {
	if (drawn == CONTROL_HIDDEN || bar == drawn) {
		return true;
	}
	if (bar == CONTROL_HIDDEN) {
		return false;
	}
	const DisplayRect above =
		controls_overlay_place(bar, screen.size, screen.rotation);
	const DisplayRect below =
		controls_overlay_place(drawn, screen.size, screen.rotation);
	return above.width >= below.width;
}

static void draw_controls(uint16_t* frame) {
	const OverlaySpan span =
		controls_overlay_draw(&controls, frame, screen.size, screen.rotation);
	if (span.count == 0) {
		return;
	}
	const esp_err_t result = esp_cache_msync(
		frame + span.first, span.count * sizeof(*frame),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Controls overlay sync failed: %s",
				 esp_err_to_name(result));
	}
}

static bool bar_inside(ControlKind bar, const DisplayPlacement* placement) {
	const DisplayRect place =
		controls_overlay_place(bar, screen.size, screen.rotation);
	if (bar == CONTROL_HIDDEN || place.width == 0) {
		return true;
	}
	const size_t corners[] = {
		display_pixel(screen.size, screen.rotation, place.x, place.y),
		display_pixel(screen.size, screen.rotation, place.x + place.width - 1U,
					  place.y + place.height - 1U)};
	for (size_t i = 0; i < 2; i++) {
		const size_t x = corners[i] % screen.size.width;
		const size_t y = corners[i] / screen.size.width;
		if (x < placement->x || x >= placement->x + placement->width ||
			y < placement->y || y >= placement->y + placement->height) {
			return false;
		}
	}
	return true;
}

static DisplayRect changed_rows(const FramebufferView* view, uint32_t drawn) {
	unsigned int top = FRAMEBUFFER_BANDS;
	unsigned int end = 0;
	for (unsigned int i = 0; i < FRAMEBUFFER_BANDS; i++) {
		if ((int32_t)(view->bands[i] - drawn) > 0) {
			top = top < i ? top : i;
			end = i + 1U;
		}
	}
	top = (top > 0 ? top - 1U : 0) * FRAMEBUFFER_BAND_LINES;
	end = (end + 1U) * FRAMEBUFFER_BAND_LINES;
	end = end < view->height ? end : view->height;
	return (DisplayRect){0, top, view->width, top < end ? end - top : 0};
}

static size_t panel_pixel(unsigned int x, unsigned int y) {
	return display_pixel(screen.size, screen.rotation, x, y);
}

static void present_frames(void* context) {
	(void)context;
	bool redraw = false;
	unsigned int front = 0;
#if CONFIG_LOG_DEFAULT_LEVEL_DEBUG
	uint32_t rendered = 0;
#endif
	uint32_t shown = 0;
	uint32_t queued_controls = 0;
	DrawnFrame frames[DISPLAY_PORT_FRAMES] = {0};
	while (true) {
		if (display_ppa_pending()) {
			if (!display_ppa_wait(IDLE_MS)) {
				apply_pending_brightness(queued_controls);
				continue;
			}
			framebuffer_read_end(source);
			ESP_LOGI(tag, "%s resumed: the late DMA transfer finished.",
					 screen.name);
		}
		if (!palette_finish(source, IDLE_MS)) {
			continue;
		}
		DisplayAnimation* animate = atomic_load(&animation);
		if (animate != NULL && !animate(source)) {
			atomic_store(&animation, NULL);
		}
		const bool scanning = display_output_scanning();
		apply_pending_brightness(scanning ? 0 : queued_controls);
		if (scanning) {
			display_output_wait_frame(IDLE_MS);
			continue;
		}
		int asked = LOAN_ASKED;
		if (atomic_load(&loan) == LOAN_ASKED) {
			frames[1U - front] = (DrawnFrame){0};
			lent = screen.frames[1U - front];
			(void)esp_cache_msync(lent, screen.frame_bytes,
								  ESP_CACHE_MSYNC_FLAG_DIR_M2C);
			(void)atomic_compare_exchange_strong(&loan, &asked, LOAN_GIVEN);
		}
		if (framebuffer_panel_asked(source)) {
			if (!framebuffer_panel_granted(source)) {
				front_shown = front;
				source->panel.origin =
					screen.frames[front_shown] + panel_pixel(0, 0);
				memset(frames, 0, sizeof(frames));
				atomic_store(&source->overlay_shape, 0);
				atomic_store(&shown_picture,
							 source->panel.width << 16 | source->panel.height);
				framebuffer_panel_grant(source, true);
			}
			if (controls_changed()) {
				atomic_store(
					&source->overlay_shape,
					(controls.level & OVERLAY_LEVEL) |
						(controls.muted ? OVERLAY_MUTED : 0U) |
						((uint32_t)controls.kind << OVERLAY_KIND_SHIFT));
				atomic_fetch_add(&source->overlay_changes, 1);
			}
			apply_pending_brightness(atomic_load(&controls_request));
			xSemaphoreTake(published, pdMS_TO_TICKS(IDLE_MS));
			continue;
		}
		if (framebuffer_panel_granted(source)) {
			framebuffer_panel_grant(source, false);
			memset(frames, 0, sizeof(frames));
			redraw = true;
		}
		if (controls_changed()) {
			redraw = true;
		}
		FramebufferView view;
		if (!framebuffer_read_begin(source, &view)) {
			xSemaphoreTake(published, 1);
			continue;
		}
		DisplayPlacement placement = {0};
		const DisplayStep step =
			display_step(&view, redraw ? view.number - 1U : shown, screen.size,
						 screen.rotation, &placement);
		if (step == DISPLAY_KEEP) {
			framebuffer_read_end(source);
#if CONFIG_ESP386_DISPLAY_FPS
			fps_overlay_kept(screen.frames[front], screen.size,
							 screen.rotation);
#endif
			xSemaphoreTake(published, pdMS_TO_TICKS(IDLE_MS));
			continue;
		}
		const unsigned int back =
			atomic_load(&loan) == LOAN_GIVEN ? front : 1U - front;
#if CONFIG_ESP386_DISPLAY_FPS || CONFIG_LOG_DEFAULT_LEVEL_DEBUG
		const int64_t started = esp_timer_get_time();
#endif
		DrawnFrame* drawn = &frames[back];
		const DrawnFrame before = *drawn;
		*drawn = (DrawnFrame){0};
		const bool placed =
			step == DISPLAY_RENDER &&
			memcmp(&before.placement, &placement, sizeof(placement)) == 0;
		const bool part =
			placed && before.bar == CONTROL_HIDDEN &&
			before.pixels == view.pixels && before.picture != 0 &&
			view.height <= FRAMEBUFFER_BANDS * FRAMEBUFFER_BAND_LINES;
		const DisplayRect rows =
			part ? changed_rows(&view, before.picture) : (DisplayRect){0};
		const bool keep_picture = (part && rows.height == 0) ||
								  (placed && before.picture == view.number &&
								   bar_covers(controls.kind, before.bar));
		esp_err_t result = ESP_OK;
		if (keep_picture) {
			result = ESP_OK;
		} else if (step == DISPLAY_RENDER) {
			const bool uncover = placed && before.picture == view.number &&
								 before.bar != CONTROL_HIDDEN &&
								 bar_inside(before.bar, &placement);
			const DisplayRect bar = controls_overlay_place(
				before.bar, screen.size, screen.rotation);
			const bool clear = !placed || !bar_inside(before.bar, &placement);
			result = display_ppa_render(
				source, &view, &placement, clear, before.bar != CONTROL_HIDDEN,
				uncover ? &bar : NULL, part ? &rows : NULL, back != front,
				screen.frames[back]);
			if (display_ppa_pending()) {
				ESP_LOGE(tag, "%s paused: DMA still reading the canvas",
						 screen.name);
				continue;
			}
		} else {
			memset(screen.frames[back], 0, screen.frame_bytes);
			result = esp_cache_msync(screen.frames[back], screen.frame_bytes,
									 ESP_CACHE_MSYNC_FLAG_DIR_C2M);
		}
		framebuffer_read_end(source);
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Render failed: %s", esp_err_to_name(result));
			vTaskDelay(pdMS_TO_TICKS(IDLE_MS));
			continue;
		}
		draw_controls(screen.frames[back]);
#if CONFIG_ESP386_DISPLAY_FPS || CONFIG_LOG_DEFAULT_LEVEL_DEBUG
		const int64_t render_us = esp_timer_get_time() - started;
#endif
#if CONFIG_ESP386_DISPLAY_FPS
		fps_overlay_drawn(screen.frames[back], screen.size, screen.rotation,
						  (uint32_t)render_us);
#endif
		result = display_output_present(screen.frames[back]);
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Present failed: %s", esp_err_to_name(result));
			vTaskDelay(pdMS_TO_TICKS(IDLE_MS));
			continue;
		}
		shown = view.number;
		redraw = false;
		*drawn = (DrawnFrame){.placement = placement,
							  .picture = view.number,
							  .controls = controls_seen,
							  .bar = controls.kind,
							  .pixels = view.pixels};
		atomic_store(&shown_picture,
					 placement.picture.width << 16 | placement.picture.height);
		front = back;
		queued_controls = controls_seen;
#if CONFIG_LOG_DEFAULT_LEVEL_DEBUG
		rendered++;
		if (rendered % 300U == 0) {
			ESP_LOGI(tag,
					 "Frames=%" PRIu32 " render=%" PRId64
					 "us path=%s free PSRAM=%zu",
					 rendered, render_us,
					 keep_picture             ? "kept"
					 : step == DISPLAY_RENDER ? display_ppa_path()
											  : "black",
					 psram_free());
		}
#endif
	}
}

static void flush_panel(unsigned int x, unsigned int y, unsigned int width,
						unsigned int height) {
	const size_t corners[] = {panel_pixel(x, y), panel_pixel(x + width - 1U, y),
							  panel_pixel(x, y + height - 1U),
							  panel_pixel(x + width - 1U, y + height - 1U)};
	size_t first = corners[0];
	size_t last = corners[0];
	for (size_t i = 1; i < sizeof(corners) / sizeof(corners[0]); i++) {
		first = corners[i] < first ? corners[i] : first;
		last = corners[i] > last ? corners[i] : last;
	}
	(void)esp_cache_msync(
		screen.frames[front_shown] + first,
		(last - first + 1U) * sizeof(uint16_t),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

static FramebufferRect direct_overlay(unsigned int shape, bool paint) {
	const ControlsOverlay bar = {
		.kind = (ControlKind)(shape >> OVERLAY_KIND_SHIFT),
		.level = shape & OVERLAY_LEVEL,
		.muted = (shape & OVERLAY_MUTED) != 0};
	const DisplayRect place =
		controls_overlay_place(bar.kind, screen.size, screen.rotation);
	if (bar.kind == CONTROL_HIDDEN || place.width == 0) {
		return (FramebufferRect){0};
	}
	if (paint) {
		(void)controls_overlay_draw(&bar, screen.frames[front_shown],
									screen.size, screen.rotation);
	}
	return (FramebufferRect){place.x, place.y, place.width, place.height};
}

static void describe_panel(void) {
	const bool turned = screen.rotation != DISPLAY_ROTATION_0;
	const ptrdiff_t origin = (ptrdiff_t)panel_pixel(0, 0);
	source->panel = (FramebufferPanel){
		.origin = screen.frames[0] + origin,
		.across = (ptrdiff_t)panel_pixel(1, 0) - origin,
		.down = (ptrdiff_t)panel_pixel(0, 1) - origin,
		.width = turned ? screen.size.height : screen.size.width,
		.height = turned ? screen.size.width : screen.size.height};
	source->flush = flush_panel;
	source->overlay = direct_overlay;
}

static void close_port(void) {
	if (!display_ppa_close() || !display_output_close()) {
		return;
	}
	palette_close(source);
	picture_move_close(source);
	picture_draw_close(source);
	if (published) {
		framebuffer_listen(source, NULL, NULL);
		vSemaphoreDelete(published);
		published = NULL;
	}
	source = NULL;
}

static esp_err_t start_presentation(void) {
	esp_err_t result = display_output_open(&screen);
	if (result != ESP_OK) {
		return result;
	}
	published = xSemaphoreCreateBinary();
	if (!published) {
		return ESP_ERR_NO_MEM;
	}
	framebuffer_listen(source, framebuffer_published, NULL);
	describe_panel();
	if (screen.frame_us > FRAMEBUFFER_INTERVAL_US) {
		atomic_store(&source->interval_us, screen.frame_us / 16U * 15U);
	}
	result = display_ppa_open(&screen);
	if (result != ESP_OK) {
		return result;
	}
	result = display_output_start();
	if (result != ESP_OK) {
		return result;
	}
	const esp_err_t draws = picture_draw_open(source);
	if (draws != ESP_OK) {
		ESP_LOGE(tag, "Fills and bitmaps stay on the CPU: %s",
				 esp_err_to_name(draws));
		picture_draw_close(source);
	}
	const esp_err_t converts = palette_open(source);
	if (converts != ESP_OK) {
		ESP_LOGE(tag, "Colors stay on the CPU: %s", esp_err_to_name(converts));
		palette_close(source);
	}
	const esp_err_t moves = picture_move_open(
		source, (SpareFrame){borrow_hidden_frame, give_back_hidden_frame});
	if (moves != ESP_OK) {
		ESP_LOGE(tag, "Moves stay on the CPU: %s", esp_err_to_name(moves));
		picture_move_close(source);
	}
	if (xTaskCreatePinnedToCore(present_frames, "display", STACK_DISPLAY, NULL,
								PRIORITY_DISPLAY, &display_task,
								CORE_DEVICES) != pdPASS) {
		return ESP_ERR_NO_MEM;
	}
	psram_lender((PsramLender){lend_hidden_frame, take_back_hidden_frame});
	return ESP_OK;
}

static const DisplayStatus inactive = {.message = "Display: Waiting for guest"};
static _Atomic(const DisplayStatus*) current_status = &inactive;

const DisplayStatus* display_port_status(void) {
	return atomic_load(&current_status);
}

static void describe_output(DisplayStatus* status, esp_err_t result,
							size_t largest) {
	status->on = result == ESP_OK;
	if (status->on) {
		(void)snprintf(status->message, sizeof(status->message),
					   "Display: %s %ux%u, %zu KB", screen.name,
					   screen.size.width, screen.size.height,
					   DISPLAY_PORT_FRAMES * screen.frame_bytes / 1024);
	} else if (result == ESP_ERR_NOT_FOUND) {
		(void)snprintf(status->message, sizeof(status->message),
					   "Display: No monitor at startup");
	} else if (result == ESP_ERR_NO_MEM) {
		(void)snprintf(status->message, sizeof(status->message),
					   "Display: Allocation failed, "
					   "largest block %zu KB",
					   largest / 1024);
	} else {
		(void)snprintf(status->message, sizeof(status->message),
					   "Display off: %s.", esp_err_to_name(result));
	}
}

bool display_port_start(Framebuffer* framebuffer) {
	static DisplayStatus status;
	if (source != NULL) {
		return false;
	}
	if (framebuffer == NULL) {
		(void)snprintf(status.message, sizeof(status.message),
					   "Display: Canvas allocation failed");
	} else {
		const size_t largest = psram_largest();
		source = framebuffer;
		const esp_err_t result = start_presentation();
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Display start failed: %s, free PSRAM=%zu",
					 esp_err_to_name(result), psram_free());
			close_port();
		}
		describe_output(&status, result, largest);
	}
	atomic_store(&current_status, &status);
	return status.on;
}
