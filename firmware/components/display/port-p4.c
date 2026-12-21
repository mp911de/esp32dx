#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "board-display.h"
#include "board-i2c.h"
#include "board-lt8912b.h"
#include "config.h"
#include "display.h"
#include "driver/i2c_master.h"
#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_clk_tree.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_private/esp_clk_tree_common.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "level-bar.h"
#include "overlay.h"
#include "port-display.h"
#include "priority.h"
#include "psram.h"
#include "rpi_touch_display_2.h"
#include "task-stacks.h"

enum {
	IDLE_MS = 16,
	CONVERT_TIMEOUT_MS = 100,
	BAR_US = 1500000,
	LEVELS_LATE_US = 200000,
	BAR_LEVEL = 0xff,
	BAR_MUTED = 0x100,
	BAR_KIND_SHIFT = 12,
	BAR_SERIAL = 0x10000
};

typedef struct {
	const char* name;
	unsigned int width;
	unsigned int height;
	unsigned int hfp;
	unsigned int hsync;
	unsigned int hbp;
	unsigned int vfp;
	unsigned int vsync;
	unsigned int vbp;
	uint32_t clock_hz;
	unsigned int lanes;
	unsigned int lane_mbps;
	unsigned int frames;
	DisplayRotation rotation;
} DisplayMode;

typedef struct {
	const char* name;
	unsigned int frames;
	rpi_touch_display_2_mode_t timing;
} PanelTiming;

static const PanelTiming panel_timings[] = {
	{"Touch Display 2 5 inch",
	 2,
	 {110, 2, 105, 100, 2, 100, 80, 1000, false,
	  MIPI_DSI_VIDEO_BURST_WITH_SYNC_PULSES, LCD_COLOR_FMT_RGB565}},
	{"Touch Display 2 7 inch",
	 2,
	 {239, 33, 50, 20, 2, 30, 80, 1000, false,
	  MIPI_DSI_VIDEO_BURST_WITH_SYNC_PULSES, LCD_COLOR_FMT_RGB565}},
	{"Touch Display 2 10.1 inch",
	 1,
	 {8, 10, 30, 185, 4, 28, 80, 640, true,
	  MIPI_DSI_VIDEO_NON_BURST_WITH_SYNC_PULSES, LCD_COLOR_FMT_RGB565}},
};

static const char* const tag = "display";

static uint32_t display_mode_millihertz(const DisplayMode* mode) {
	const uint64_t total =
		(uint64_t)(mode->width + mode->hfp + mode->hsync + mode->hbp) *
		(mode->height + mode->vfp + mode->vsync + mode->vbp);
	return (uint32_t)((uint64_t)mode->clock_hz * 1000U / total);
}
static const DisplayMode hdmi = {.name = "HDMI",
								 .width = DISPLAY_HDMI_WIDTH,
								 .height = DISPLAY_HDMI_HEIGHT,
								 .hfp = DISPLAY_HDMI_HFP,
								 .hsync = DISPLAY_HDMI_HSYNC,
								 .hbp = DISPLAY_HDMI_HBP,
								 .vfp = DISPLAY_HDMI_VFP,
								 .vsync = DISPLAY_HDMI_VSYNC,
								 .vbp = DISPLAY_HDMI_VBP,
								 .clock_hz = DISPLAY_HDMI_CLOCK_HZ,
								 .lanes = DISPLAY_DSI_LANES,
								 .lane_mbps = DISPLAY_DSI_LANE_MBPS,
								 .frames = DISPLAY_PORT_FRAMES,
								 .rotation = DISPLAY_ROTATION_0};
static const DisplayMode* mode;
static DisplayMode touch_display;
static const PanelTiming* attached;
static DisplaySize output;
static size_t frame_bytes;
static size_t claimed_bytes;
static esp_lcd_panel_handle_t panel;
static esp_lcd_dsi_bus_handle_t dsi;
static esp_ldo_channel_handle_t phy_power;
static i2c_master_bus_handle_t i2c;
static bool own_apll;
static ppa_client_handle_t converter;
static uint16_t* frames[DISPLAY_PORT_FRAMES];
static Framebuffer* source;
static SemaphoreHandle_t frame_done;
static SemaphoreHandle_t published;
static SemaphoreHandle_t converted;
static bool converting;
static TaskHandle_t display_task;
static DisplayAnimation* _Atomic animation;
static _Atomic uint32_t dma_frames;
static _Atomic uint32_t bar_request;
static atomic_uint brightness = START_BRIGHTNESS;
static atomic_uint volume;
static DisplayVolume* _Atomic volume_changed;
static LevelBar level_bar;
static uint32_t bar_seen;

static bool IRAM_ATTR frame_complete(esp_lcd_panel_handle_t completed_panel,
									 esp_lcd_dpi_panel_event_data_t* event,
									 void* context) {
	(void)completed_panel;
	(void)event;
	(void)context;
	atomic_fetch_add(&dma_frames, 1);
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(frame_done, &wake);
	return wake == pdTRUE;
}

static void framebuffer_published(void* context) {
	(void)context;
	xSemaphoreGive(published);
}

static bool IRAM_ATTR conversion_done(ppa_client_handle_t client,
									  ppa_event_data_t* event, void* context) {
	(void)client;
	(void)event;
	(void)context;
	BaseType_t wake = pdFALSE;
	xSemaphoreGiveFromISR(converted, &wake);
	return wake == pdTRUE;
}

static bool conversion_finished(TickType_t wait) {
	if (converting && xSemaphoreTake(converted, wait) == pdTRUE) {
		converting = false;
	}
	return !converting;
}

static ppa_srm_rotation_angle_t ppa_angle(DisplayRotation rotation) {
	return rotation == DISPLAY_ROTATION_90    ? PPA_SRM_ROTATION_ANGLE_270
		   : rotation == DISPLAY_ROTATION_270 ? PPA_SRM_ROTATION_ANGLE_90
											  : PPA_SRM_ROTATION_ANGLE_0;
}

static esp_err_t convert_native(const DisplayPlacement* placement,
								const uint16_t* rows, unsigned int left,
								size_t stride, const DisplayRect* kept,
								uint16_t* frame) {
	if (kept == NULL) {
		if (!display_clear_bars_rgb565(placement, frame, output.width)) {
			return ESP_ERR_INVALID_SIZE;
		}
		const esp_err_t result =
			esp_cache_msync(frame, frame_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
		if (result != ESP_OK) {
			return result;
		}
	}
	DisplayPart parts[DISPLAY_PARTS];
	const size_t count = display_parts(placement, kept, parts);
	for (size_t i = 0; i < count; i++) {
		const DisplayPart* part = &parts[i];
		const ppa_srm_oper_config_t operation = {
			.in = {.buffer = rows,
				   .pic_w = (uint32_t)stride,
				   .pic_h = placement->picture.height,
				   .block_w = part->picture.width,
				   .block_h = part->picture.height,
				   .block_offset_x = left + part->picture.x,
				   .block_offset_y = part->picture.y,
				   .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
			.out = {.buffer = frame,
					.buffer_size = frame_bytes,
					.pic_w = output.width,
					.pic_h = output.height,
					.block_offset_x = part->x,
					.block_offset_y = part->y,
					.srm_cm = PPA_SRM_COLOR_MODE_RGB565},
			.rotation_angle = ppa_angle(placement->rotation),
			.scale_x = (float)placement->scale_x / 16.0F,
			.scale_y = (float)placement->scale_y / 16.0F,
			.mode = PPA_TRANS_MODE_NON_BLOCKING};
		const esp_err_t result =
			ppa_do_scale_rotate_mirror(converter, &operation);
		if (result != ESP_OK) {
			return result;
		}
		converting = true;
		if (!conversion_finished(pdMS_TO_TICKS(CONVERT_TIMEOUT_MS))) {
			return ESP_ERR_TIMEOUT;
		}
	}
	return ESP_OK;
}

static esp_err_t check_converter(void) {
	uint16_t* rows = frames[0];
	const size_t stride = source->stride;
	const bool turned = mode->rotation != DISPLAY_ROTATION_0;
	const unsigned int across = turned ? output.height : output.width;
	const unsigned int down = turned ? output.width : output.height;
	unsigned int height_room =
		(unsigned int)(frame_bytes / sizeof(*rows) / stride);
	height_room = height_room < down ? height_room : down;
	const unsigned int width_room =
		stride < across ? (unsigned int)stride : across;
	const DisplaySize sizes[] = {{720, 400},
								 {width_room < 800 ? width_room : 800,
								  height_room < 600 ? height_room : 600},
								 {width_room, height_room}};
	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		DisplayPlacement placement;
		if (sizes[i].width > stride || sizes[i].height > height_room ||
			!display_place(sizes[i], output, mode->rotation, &placement)) {
			return ESP_ERR_INVALID_SIZE;
		}
		if (placement.scale_x != 16 || placement.scale_y != 16) {
			continue;
		}
		const unsigned int left = (unsigned int)(stride - sizes[i].width) / 2;
		for (unsigned int y = 0; y < sizes[i].height; y++) {
			for (unsigned int x = 0; x < sizes[i].width; x++) {
				rows[(size_t)y * stride + left + x] = framebuffer_rgb565(
					((x & 255U) << 16) | ((y & 255U) << 8) | ((x + y) & 255U));
			}
		}
		esp_err_t result =
			convert_native(&placement, rows, left, stride, NULL, frames[1]);
		if (result != ESP_OK) {
			return result;
		}
		unsigned int mismatches = 0;
		for (unsigned int y = 0; y < output.height; y++) {
			for (unsigned int x = 0; x < output.width; x++) {
				const bool inside = x >= placement.x && y >= placement.y &&
									x < placement.x + placement.width &&
									y < placement.y + placement.height;
				const unsigned int dx = x - placement.x;
				const unsigned int dy = y - placement.y;
				unsigned int px = dx;
				unsigned int py = dy;
				if (placement.rotation == DISPLAY_ROTATION_90) {
					px = dy;
					py = placement.picture.height - 1U - dx;
				} else if (placement.rotation == DISPLAY_ROTATION_270) {
					px = placement.picture.width - 1U - dy;
					py = dx;
				}
				const uint16_t expected =
					inside ? rows[(size_t)py * stride + left + px] : 0;
				const uint16_t actual = frames[1][(size_t)y * output.width + x];
				if (actual != expected) {
					ESP_LOGE(tag,
							 "PPA reference parity failed %ux%u at %u,%u: "
							 "expected %04x from %u,%u, got %04x",
							 sizes[i].width, sizes[i].height, x, y, expected,
							 px, py, actual);
					if (++mismatches >= 6) {
						return ESP_ERR_INVALID_CRC;
					}
				}
			}
		}
		if (mismatches != 0) {
			return ESP_ERR_INVALID_CRC;
		}
		ESP_LOGI(tag, "PPA reference parity passed %ux%u", sizes[i].width,
				 sizes[i].height);
	}
	for (unsigned int i = 0; i < mode->frames; i++) {
		memset(frames[i], 0, frame_bytes);
		esp_err_t result = esp_cache_msync(frames[i], frame_bytes,
										   ESP_CACHE_MSYNC_FLAG_DIR_C2M);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

static esp_err_t render(const FramebufferView* view,
						const DisplayPlacement* placement,
						const DisplayRect* kept, uint16_t* frame) {
	const unsigned int left =
		(unsigned int)((size_t)(view->pixels - source->canvas) % view->stride);
	return convert_native(placement, view->pixels - left, left, view->stride,
						  kept, frame);
}

static void request_bar(const LevelBar* bar) {
	const uint32_t shape = (bar->level & BAR_LEVEL) |
						   (bar->muted ? BAR_MUTED : 0U) |
						   ((uint32_t)bar->kind << BAR_KIND_SHIFT);
	uint32_t old = atomic_load(&bar_request);
	while (!atomic_compare_exchange_weak(
		&bar_request, &old,
		((old & ~(BAR_SERIAL - 1U)) + BAR_SERIAL) | shape)) {
	}
}

void display_port_brightness(unsigned int level) {
	atomic_store(&brightness, level);
	request_bar(&(LevelBar){.kind = LEVEL_BAR_BRIGHTNESS, .level = level});
}

void display_port_volume(unsigned int level, bool muted,
						 DisplayVolume* changed) {
	const unsigned int wanted = muted ? 0 : level;
	if (display_task == NULL) {
		changed(wanted);
		return;
	}
	atomic_store(&volume, wanted);
	atomic_store(&volume_changed, changed);
	request_bar(
		&(LevelBar){.kind = LEVEL_BAR_VOLUME, .level = level, .muted = muted});
}

static void update_backlight(void) {
	static unsigned int applied = START_BRIGHTNESS;
	const unsigned int level = atomic_load(&brightness);
	if (attached == NULL || level == applied) {
		return;
	}
	applied = level;
	const esp_err_t result =
		esp_lcd_panel_set_brightness(panel, display_backlight_percent(level));
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Backlight level %u failed: %s", level,
				 esp_err_to_name(result));
	}
}

static void apply_presented_levels(uint32_t presented) {
	static uint32_t levels_applied;
	static int64_t waiting_since;
	const int64_t now = esp_timer_get_time();
	const uint32_t request = atomic_load(&bar_request);
	if (request == levels_applied) {
		waiting_since = 0;
		return;
	}
	if (waiting_since == 0) {
		waiting_since = now;
	}
	if (request != presented && now - waiting_since < LEVELS_LATE_US) {
		return;
	}
	waiting_since = 0;
	levels_applied = request;
	update_backlight();
	DisplayVolume* const changed = atomic_load(&volume_changed);
	if (changed != NULL) {
		changed(atomic_load(&volume));
	}
}

void display_port_animate(DisplayAnimation* animate) {
	atomic_store(&animation, animate);
	xSemaphoreGive(published);
}

static bool level_bar_changed(void) {
	static int64_t hide_at;
	const int64_t now = esp_timer_get_time();
	const uint32_t request = atomic_load(&bar_request);
	if (request != bar_seen) {
		bar_seen = request;
		const LevelBar wanted = {
			.kind =
				(LevelBarKind)((request & (BAR_SERIAL - 1U)) >> BAR_KIND_SHIFT),
			.level = request & BAR_LEVEL,
			.muted = (request & BAR_MUTED) != 0};
		if (wanted.kind != LEVEL_BAR_BRIGHTNESS || attached != NULL) {
			level_bar = wanted;
			hide_at = now + BAR_US;
			return true;
		}
	}
	if (level_bar.kind == LEVEL_BAR_HIDDEN || now < hide_at) {
		return false;
	}
	level_bar.kind = LEVEL_BAR_HIDDEN;
	return true;
}

static void draw_level_bar(uint16_t* frame) {
	const LevelBarSpan span =
		level_bar_draw(&level_bar, frame, output, mode->rotation);
	if (span.count == 0) {
		return;
	}
	const esp_err_t result = esp_cache_msync(
		frame + span.first, span.count * sizeof(*frame),
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Level bar sync failed: %s", esp_err_to_name(result));
	}
}

static void run(void* context) {
	(void)context;
	bool redraw = false;
	unsigned int front = 0;
#if CONFIG_LOG_DEFAULT_LEVEL_DEBUG
	uint32_t rendered = 0;
#endif
	uint32_t shown = 0;
	uint32_t reusable = 0;
	uint32_t queued_bar = 0;
	uint32_t drawn_bar = 0;
	DisplayPlacement drawn = {0};
	bool paused = false;
	while (true) {
		DisplayAnimation* animate = atomic_load(&animation);
		if (animate != NULL && !animate(source)) {
			atomic_store(&animation, NULL);
		}
		const bool scanning =
			(int32_t)(atomic_load(&dma_frames) - reusable) < 0;
		apply_presented_levels(scanning ? 0 : queued_bar);
		if (scanning) {
			xSemaphoreTake(frame_done, pdMS_TO_TICKS(IDLE_MS));
			continue;
		}
		if (!conversion_finished(pdMS_TO_TICKS(IDLE_MS))) {
			continue;
		}
		if (paused) {
			ESP_LOGI(tag, "%s resumed: the late PPA conversion finished.",
					 mode->name);
			paused = false;
		}
		redraw |= level_bar_changed();
		FramebufferView view;
		if (!framebuffer_read_begin(source, &view)) {
			xSemaphoreTake(published, 1);
			continue;
		}
		DisplayPlacement placement;
		const DisplayStep step =
			display_step(&view, redraw ? view.number - 1U : shown, output,
						 mode->rotation, &placement);
		if (step == DISPLAY_KEEP) {
			framebuffer_read_end(source);
#if CONFIG_ESP386_DISPLAY_FPS
			display_overlay_kept(frames[front], output, mode->rotation);
#endif
			xSemaphoreTake(published, pdMS_TO_TICKS(IDLE_MS));
			continue;
		}
		unsigned int back = mode->frames == 1 ? 0U : 1U - front;
#if CONFIG_ESP386_DISPLAY_FPS || CONFIG_LOG_DEFAULT_LEVEL_DEBUG
		const int64_t started = esp_timer_get_time();
#endif
		const bool keep_bar = mode->frames == 1 && step == DISPLAY_RENDER &&
							  level_bar.kind != LEVEL_BAR_HIDDEN &&
							  memcmp(&drawn, &placement, sizeof(drawn)) == 0;
		drawn = (DisplayPlacement){0};
		esp_err_t result = ESP_OK;
		if (step == DISPLAY_RENDER) {
			const DisplayRect bar = level_bar_place(output, mode->rotation);
			result =
				render(&view, &placement, keep_bar ? &bar : NULL, frames[back]);
			framebuffer_read_end(source);
		} else {
			framebuffer_read_end(source);
			memset(frames[back], 0, frame_bytes);
			result = esp_cache_msync(frames[back], frame_bytes,
									 ESP_CACHE_MSYNC_FLAG_DIR_C2M);
		}
		if (result == ESP_ERR_TIMEOUT) {
			ESP_LOGE(tag,
					 "%s paused: a PPA conversion did not finish within %d "
					 "ms. The output keeps the last picture until it does.",
					 mode->name, CONVERT_TIMEOUT_MS);
			paused = true;
			continue;
		}
		shown = view.number;
		redraw = false;
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Render failed: %s", esp_err_to_name(result));
			continue;
		}
		if (step == DISPLAY_RENDER) {
			drawn = placement;
		}
		if (!keep_bar || drawn_bar != bar_seen) {
			draw_level_bar(frames[back]);
			drawn_bar = bar_seen;
		}
#if CONFIG_ESP386_DISPLAY_FPS || CONFIG_LOG_DEFAULT_LEVEL_DEBUG
		const int64_t render_us = esp_timer_get_time() - started;
#endif
#if CONFIG_ESP386_DISPLAY_FPS
		display_overlay_drawn(frames[back], output, mode->rotation,
							  (uint32_t)render_us);
#endif
		result = esp_lcd_panel_draw_bitmap(panel, 0, 0, (int)output.width,
										   (int)output.height, frames[back]);
		if (result != ESP_OK) {
			ESP_LOGE(tag, "Present failed: %s", esp_err_to_name(result));
			continue;
		}
		reusable = atomic_load(&dma_frames) + 2U;
		front = back;
		queued_bar = bar_seen;
#if CONFIG_LOG_DEFAULT_LEVEL_DEBUG
		rendered++;
		if (rendered % 300U == 0) {
			ESP_LOGI(tag,
					 "Frames=%" PRIu32 " render=%" PRId64
					 "us path=%s free PSRAM=%zu",
					 rendered, render_us, display_path(step), psram_free());
		}
#endif
	}
}

static void close_port(void) {
	if (!conversion_finished(pdMS_TO_TICKS(CONVERT_TIMEOUT_MS))) {
		ESP_LOGE(tag,
				 "Display off: a PPA conversion never finished, so its frames "
				 "and converter stay reserved until the Device restarts.");
		return;
	}
	if (panel) {
		esp_lcd_panel_del(panel);
		panel = NULL;
	}
	if (claimed_bytes) {
		psram_release(PSRAM_PICTURE, claimed_bytes);
		claimed_bytes = 0;
	}
	if (converter) {
		ppa_unregister_client(converter);
		converter = NULL;
	}
	if (dsi) {
		esp_lcd_del_dsi_bus(dsi);
		dsi = NULL;
	}
	if (own_apll) {
		esp_clk_tree_enable_src(SOC_MOD_CLK_APLL, false);
		own_apll = false;
	}
	if (phy_power) {
		esp_ldo_release_channel(phy_power);
		phy_power = NULL;
	}
	display_bridge_close();
	i2c = NULL;
	attached = NULL;
	mode = NULL;
	if (frame_done) {
		vSemaphoreDelete(frame_done);
		frame_done = NULL;
	}
	if (published) {
		if (source) {
			framebuffer_listen(source, NULL, NULL);
		}
		vSemaphoreDelete(published);
		published = NULL;
	}
	if (converted) {
		vSemaphoreDelete(converted);
		converted = NULL;
	}
	source = NULL;
}

#if CONFIG_LOG_DEFAULT_LEVEL_DEBUG
static void log_answers(const char* pins, i2c_master_bus_handle_t bus) {
	char found[(0x78 - 0x08) * 5 + 1] = "";
	size_t used = 0;
	for (uint16_t address = 0x08; address < 0x78; address++) {
		if (i2c_master_probe(bus, address, 20) == ESP_OK) {
			used += (size_t)snprintf(found + used, sizeof(found) - used,
									 " 0x%02x", address);
		}
	}
	ESP_LOGI(tag, "I2C on %s answers at:%s", pins,
			 used == 0 ? " nothing" : found);
}

static void log_buses(void) {
	log_answers("GPIO7/GPIO8", i2c);
	const i2c_master_bus_config_t config = {
		.i2c_port = 1,
		.sda_io_num = 22,
		.scl_io_num = 23,
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.flags.enable_internal_pullup = true};
	i2c_master_bus_handle_t second = NULL;
	const esp_err_t result = i2c_new_master_bus(&config, &second);
	if (result != ESP_OK) {
		ESP_LOGI(tag, "I2C on GPIO22/GPIO23 did not start: %s",
				 esp_err_to_name(result));
		return;
	}
	log_answers("GPIO22/GPIO23", second);
	(void)i2c_del_master_bus(second);
}
#endif

static esp_err_t choose_output(void) {
	bool connected = false;
	esp_err_t result = display_bridge_connected(i2c, &connected);
	if (result != ESP_OK) {
		return result;
	}
	if (connected) {
		mode = &hdmi;
		ESP_LOGI(tag, "Output: HDMI, the bridge reports a monitor");
		return ESP_OK;
	}
	rpi_touch_display_2_info_t info;
	result = rpi_touch_display_2_detect(i2c, &info);
	if (result == ESP_ERR_NOT_FOUND) {
		ESP_LOGI(tag, "No HDMI HPD or panel MCU at startup");
		return result;
	}
	if (result != ESP_OK) {
		return result;
	}
	for (size_t i = 0; i < sizeof(panel_timings) / sizeof(panel_timings[0]);
		 i++) {
		if (strcmp(info.name, panel_timings[i].name) == 0) {
			attached = &panel_timings[i];
		}
	}
	if (attached == NULL) {
		ESP_LOGE(tag, "%s has no timing here", info.name);
		return ESP_ERR_NOT_SUPPORTED;
	}
	const rpi_touch_display_2_mode_t* timing = &attached->timing;
	touch_display = (DisplayMode){.name = info.name,
								  .width = info.width,
								  .height = info.height,
								  .hfp = timing->hfp,
								  .hsync = timing->hsync,
								  .hbp = timing->hbp,
								  .vfp = timing->vfp,
								  .vsync = timing->vsync,
								  .vbp = timing->vbp,
								  .clock_hz = timing->clock_mhz * 1000000U,
								  .lanes = DISPLAY_DSI_LANES,
								  .lane_mbps = timing->lane_mbps,
								  .frames = attached->frames,
								  .rotation = CONFIG_ESP386_DISPLAY_ROTATION};
	mode = &touch_display;
	ESP_LOGI(tag, "Output: panel, %s", mode->name);
	return ESP_OK;
}

static esp_err_t step(const char* name, esp_err_t result) {
	if (result != ESP_OK) {
		ESP_LOGE(tag, "%s %s failed: %s", mode ? mode->name : "Display", name,
				 esp_err_to_name(result));
	}
	return result;
}

static esp_err_t open_hdmi(uint32_t* actual_clock) {
	const esp_ldo_channel_config_t power = {.chan_id = DISPLAY_DSI_LDO_CHANNEL,
											.voltage_mv = DISPLAY_DSI_LDO_MV};
	esp_err_t result =
		step("DSI PHY power", esp_ldo_acquire_channel(&power, &phy_power));
	if (result != ESP_OK) {
		return result;
	}
	result = esp_clk_tree_enable_src(SOC_MOD_CLK_APLL, true);
	if (result != ESP_OK) {
		return result;
	}
	own_apll = true;
	result = esp_clk_tree_src_set_freq_hz(SOC_MOD_CLK_APLL, mode->clock_hz,
										  actual_clock);
	if (result != ESP_OK) {
		return result;
	}
	if (*actual_clock < mode->clock_hz - 1000U ||
		*actual_clock > mode->clock_hz + 1000U) {
		return ESP_ERR_INVALID_STATE;
	}
	const esp_lcd_dsi_bus_config_t bus = {
		.bus_id = 0,
		.num_data_lanes = (uint8_t)mode->lanes,
		.lane_bit_rate_mbps = (float)mode->lane_mbps,
		.flags.clock_lane_force_hs = true};
	result = step("DSI bus", esp_lcd_new_dsi_bus(&bus, &dsi));
	if (result != ESP_OK) {
		return result;
	}
	const esp_lcd_dpi_panel_config_t configuration = {
		.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_APLL,
		.dpi_clock_freq_mhz = (float)*actual_clock / 1000000.0F,
		.in_color_format = LCD_COLOR_FMT_RGB565,
		.out_color_format = LCD_COLOR_FMT_RGB565,
		.num_fbs = mode->frames,
		.video_burst_type = MIPI_DSI_VIDEO_NON_BURST_WITH_SYNC_PULSES,
		.video_timing = {.h_size = mode->width,
						 .v_size = mode->height,
						 .hsync_back_porch = mode->hbp,
						 .hsync_pulse_width = mode->hsync,
						 .hsync_front_porch = mode->hfp,
						 .vsync_back_porch = mode->vbp,
						 .vsync_pulse_width = mode->vsync,
						 .vsync_front_porch = mode->vfp},
		.flags.disable_lp = true};
	return step("DPI panel",
				esp_lcd_new_panel_dpi(dsi, &configuration, &panel));
}

static esp_err_t open_port(void) {
	esp_err_t result = board_i2c_start(&i2c);
	if (result != ESP_OK) {
		return result;
	}
#if CONFIG_LOG_DEFAULT_LEVEL_DEBUG
	log_buses();
#endif
	result = choose_output();
	if (result != ESP_OK) {
		return result;
	}
	output = (DisplaySize){mode->width, mode->height};
	frame_bytes = (size_t)mode->width * mode->height * sizeof(uint16_t);
	ESP_LOGD(tag, "%s timings h %u/%u/%u v %u/%u/%u rotation=%d", mode->name,
			 mode->hfp, mode->hsync, mode->hbp, mode->vfp, mode->vsync,
			 mode->vbp, (int)mode->rotation);
	const size_t bytes = (size_t)mode->frames * frame_bytes;
	if (!psram_claim(PSRAM_PICTURE, bytes)) {
		ESP_LOGE(tag,
				 "%s off: its frames need %zu bytes of PSRAM and its budget "
				 "beside the Guest has %zu left.",
				 mode->name, bytes, psram_room(PSRAM_PICTURE));
		return ESP_ERR_NO_MEM;
	}
	claimed_bytes = bytes;
	ESP_LOGI(tag, "%s frames claimed: %zu of %zu bytes, free PSRAM=%zu",
			 mode->name, bytes, (size_t)DISPLAY_PORT_PSRAM_BYTES, psram_free());
	uint32_t actual_clock = mode->clock_hz;
	if (attached) {
		const rpi_touch_display_2_config_t config = {
			.i2c_bus = i2c,
			.frame_buffers = (uint8_t)mode->frames,
			.mode = &attached->timing};
		result = step("Panel", rpi_touch_display_2_new(&config, NULL, &panel));
	} else {
		result = open_hdmi(&actual_clock);
	}
	if (result != ESP_OK) {
		return result;
	}
	result = esp_lcd_dpi_panel_get_frame_buffer(
		panel, mode->frames, (void**)&frames[0], (void**)&frames[1]);
	if (result != ESP_OK) {
		return result;
	}
	published = xSemaphoreCreateBinary();
	if (!published) {
		return ESP_ERR_NO_MEM;
	}
	framebuffer_listen(source, framebuffer_published, NULL);
	frame_done = xSemaphoreCreateBinary();
	if (!frame_done) {
		return ESP_ERR_NO_MEM;
	}
	converted = xSemaphoreCreateBinary();
	if (!converted) {
		return ESP_ERR_NO_MEM;
	}
	const ppa_client_config_t ppa = {.oper_type = PPA_OPERATION_SRM};
	result = ppa_register_client(&ppa, &converter);
	if (result != ESP_OK) {
		return result;
	}
	const ppa_event_callbacks_t conversion = {.on_trans_done = conversion_done};
	result = ppa_client_register_event_callbacks(converter, &conversion);
	if (result != ESP_OK) {
		return result;
	}
	if (mode->frames == 1) {
		ESP_LOGW(tag,
				 "%s PPA reference parity skipped: one frame leaves no room "
				 "for a reference picture",
				 mode->name);
		memset(frames[0], 0, frame_bytes);
		result = esp_cache_msync(frames[0], frame_bytes,
								 ESP_CACHE_MSYNC_FLAG_DIR_C2M);
	} else {
		result = step("PPA check", check_converter());
	}
	if (result != ESP_OK) {
		return result;
	}
	const esp_lcd_dpi_panel_event_callbacks_t callbacks = {
		.on_frame_buf_complete = frame_complete};
	result =
		esp_lcd_dpi_panel_register_event_callbacks(panel, &callbacks, NULL);
	if (result != ESP_OK) {
		return result;
	}
	if (!attached) {
		result = display_bridge_init(i2c);
		if (result != ESP_OK) {
			return result;
		}
	}
	result = step("DPI start", esp_lcd_panel_init(panel));
	if (result != ESP_OK) {
		return result;
	}
	ESP_LOGI(tag, "%s DPI started", mode->name);
	if (attached) {
		result = step("Backlight",
					  esp_lcd_panel_set_brightness(
						  panel, display_backlight_percent(START_BRIGHTNESS)));
		if (result != ESP_OK) {
			return result;
		}
	}
	if (xTaskCreatePinnedToCore(run, "display", STACK_DISPLAY, NULL,
								PRIORITY_DISPLAY, &display_task,
								CORE_DEVICES) != pdPASS) {
		return ESP_ERR_NO_MEM;
	}
	ESP_LOGI(tag,
			 "%s %ux%u clock=%" PRIu32
			 "Hz lanes=%u at %uMbps nominal refresh=%" PRIu32
			 "mHz Guest<=30Hz frames=%zu bytes "
			 "free PSRAM=%zu",
			 mode->name, mode->width, mode->height, actual_clock, mode->lanes,
			 mode->lane_mbps, display_mode_millihertz(mode), bytes,
			 psram_free());
	return ESP_OK;
}

static esp_err_t start_port(Framebuffer* framebuffer) {
	if (display_task) {
		return ESP_ERR_INVALID_STATE;
	}
	source = framebuffer;
	esp_err_t result = open_port();
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Display start failed: %s, free PSRAM=%zu",
				 esp_err_to_name(result), psram_free());
		close_port();
	}
	return result;
}

static const DisplayStatus inactive = {.message = "Display: Waiting for guest"};
static _Atomic(const DisplayStatus*) current_status = &inactive;

const DisplayStatus* display_port_status(void) {
	return atomic_load(&current_status);
}

static void describe_start(DisplayStatus* status, Framebuffer* framebuffer) {
	if (framebuffer == NULL) {
		(void)snprintf(status->message, sizeof(status->message),
					   "Display: Canvas allocation failed");
		return;
	}
	const size_t largest = psram_largest();
	const esp_err_t result = start_port(framebuffer);
	status->on = result == ESP_OK;
	if (status->on) {
		(void)snprintf(status->message, sizeof(status->message),
					   "Display: %s %ux%u, %zu KB", mode->name, output.width,
					   output.height, claimed_bytes / 1024);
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
	describe_start(&status, framebuffer);
	atomic_store(&current_status, &status);
	return status.on;
}
