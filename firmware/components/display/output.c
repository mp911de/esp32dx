#include "output.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "board-i2c.h"
#include "board-lt8912b.h"
#include "debug-console.h"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "esp_clk_tree.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_private/esp_clk_tree_common.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/axi_icm_ll.h"
#include "psram.h"
#include "rpi_touch_display_2.h"

#define PANEL_ROTATION 270

#if CONFIG_ESP386_TOUCH
#define TOUCH true
#else
#define TOUCH false
#endif
#if CONFIG_ESP386_TOUCH_10_INCH
#define TOUCH_10_INCH true
#else
#define TOUCH_10_INCH false
#endif

#if CONFIG_ESP386_DISPLAY_30_ROWS
#define ROWS_10_INCH 30
#else
#define ROWS_10_INCH 25
#endif

enum { SCANOUT_PRIORITY = 15 };

enum { PANEL_RETRY_MS = 20 };

enum {
	PANEL_MCU = 0x45,
	PANEL_MCU_POWER = 2,
	PANEL_MCU_BACKLIGHT = 3,
	PANEL_MCU_HZ = 100000,
	PANEL_MCU_TIMEOUT_MS = 100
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
	DisplayRotation rotation;
} DisplayMode;

typedef struct {
	const char* name;
	bool touch;
	uint8_t text_rows;
	rpi_touch_display_2_mode_t timing;
} PanelTiming;

static const PanelTiming panel_timings[] = {
	{"Touch Display 2 5 inch",
	 TOUCH,
	 25,
	 {110, 2, 105, 100, 2, 100, 80, 1000, false,
	  MIPI_DSI_VIDEO_BURST_WITH_SYNC_PULSES, LCD_COLOR_FMT_RGB565}},
	{"Touch Display 2 7 inch",
	 TOUCH,
	 25,
	 {239, 33, 50, 20, 2, 30, 80, 1000, false,
	  MIPI_DSI_VIDEO_BURST_WITH_SYNC_PULSES, LCD_COLOR_FMT_RGB565}},
	{"Touch Display 2 10.1 inch",
	 TOUCH_10_INCH,
	 ROWS_10_INCH,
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
								 .rotation = DISPLAY_ROTATION_0};
static const DisplayMode* mode;
static DisplayMode touch_display;
static const PanelTiming* attached;
static size_t claimed_bytes;
static esp_lcd_panel_handle_t panel;
static esp_lcd_dsi_bus_handle_t dsi;
static esp_ldo_channel_handle_t phy_power;
static i2c_master_bus_handle_t i2c;
static i2c_master_dev_handle_t panel_mcu;
static bool own_apll;
static uint32_t pixel_clock;
static SemaphoreHandle_t frame_done;
static _Atomic uint32_t dma_frames;
static uint32_t reusable;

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

esp_err_t display_output_set_brightness(unsigned int level) {
	const uint8_t percent = display_backlight_percent(level);
	esp_err_t result = esp_lcd_panel_set_brightness(panel, percent);
	if (result != ESP_OK) {
		vTaskDelay(pdMS_TO_TICKS(PANEL_RETRY_MS));
		result = esp_lcd_panel_set_brightness(panel, percent);
	}
	return result;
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

static esp_err_t choose_output(DisplayOutput* screen) {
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
								  .rotation = PANEL_ROTATION};
	mode = &touch_display;
	screen->touch_address = attached->touch ? info.touch_address : 0;
	screen->text_rows = attached->text_rows;
	ESP_LOGI(tag, "Output: panel, %s", mode->name);
	return ESP_OK;
}

static esp_err_t log_step(const char* name, esp_err_t result) {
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
		log_step("DSI PHY power", esp_ldo_acquire_channel(&power, &phy_power));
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
	result = log_step("DSI bus", esp_lcd_new_dsi_bus(&bus, &dsi));
	if (result != ESP_OK) {
		return result;
	}
	const esp_lcd_dpi_panel_config_t configuration = {
		.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_APLL,
		.dpi_clock_freq_mhz = (float)*actual_clock / 1000000.0F,
		.in_color_format = LCD_COLOR_FMT_RGB565,
		.out_color_format = LCD_COLOR_FMT_RGB565,
		.num_fbs = DISPLAY_PORT_FRAMES,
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
	return log_step("DPI panel",
					esp_lcd_new_panel_dpi(dsi, &configuration, &panel));
}

esp_err_t display_output_open(DisplayOutput* screen) {
	esp_err_t result = board_i2c_start(&i2c);
	if (result != ESP_OK) {
		return result;
	}
#if CONFIG_LOG_DEFAULT_LEVEL_DEBUG
	log_buses();
#endif
	*screen = (DisplayOutput){0};
	result = choose_output(screen);
	if (result != ESP_OK) {
		return result;
	}
	screen->name = mode->name;
	screen->frame_us = 1000000000U / display_mode_millihertz(mode);
	screen->has_backlight = attached != NULL;
	screen->rotation = mode->rotation;
	screen->size = (DisplaySize){mode->width, mode->height};
	screen->frame_bytes = (size_t)mode->width * mode->height * sizeof(uint16_t);
	ESP_LOGD(tag, "%s timings h %u/%u/%u v %u/%u/%u rotation=%d", mode->name,
			 mode->hfp, mode->hsync, mode->hbp, mode->vfp, mode->vsync,
			 mode->vbp, (int)mode->rotation);
	const size_t bytes = DISPLAY_PORT_FRAMES * screen->frame_bytes;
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
	pixel_clock = mode->clock_hz;
	if (attached) {
		const rpi_touch_display_2_config_t config = {
			.i2c_bus = i2c,
			.frame_buffers = DISPLAY_PORT_FRAMES,
			.mode = &attached->timing,
			.touch = attached->touch};
		result =
			log_step("Panel", rpi_touch_display_2_new(&config, NULL, &panel));
	} else {
		result = open_hdmi(&pixel_clock);
	}
	if (result != ESP_OK) {
		return result;
	}
	return esp_lcd_dpi_panel_get_frame_buffer(panel, DISPLAY_PORT_FRAMES,
											  (void**)&screen->frames[0],
											  (void**)&screen->frames[1]);
}

static esp_err_t clear_panel_register(uint8_t reg) {
	const uint8_t bytes[] = {reg, 0};
	return i2c_master_transmit(panel_mcu, bytes, sizeof(bytes),
							   PANEL_MCU_TIMEOUT_MS);
}

static void darken_panel(void) {
	(void)log_step("Backlight off", clear_panel_register(PANEL_MCU_BACKLIGHT));
	(void)log_step("Panel off", clear_panel_register(PANEL_MCU_POWER));
}

static esp_err_t darken_on_restart(void) {
	const i2c_device_config_t config = {.device_address = PANEL_MCU,
										.scl_speed_hz = PANEL_MCU_HZ};
	const esp_err_t result =
		i2c_master_bus_add_device(i2c, &config, &panel_mcu);
	return result == ESP_OK ? esp_register_shutdown_handler(darken_panel)
							: result;
}

esp_err_t display_output_start(void) {
	frame_done = xSemaphoreCreateBinary();
	if (!frame_done) {
		return ESP_ERR_NO_MEM;
	}
	reusable = atomic_load(&dma_frames);
	const esp_lcd_dpi_panel_event_callbacks_t callbacks = {
		.on_frame_buf_complete = frame_complete};
	esp_err_t result =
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
	axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0, 0, SCANOUT_PRIORITY);
	axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1, 0, SCANOUT_PRIORITY);
	result = log_step("DPI start", esp_lcd_panel_init(panel));
	if (result != ESP_OK) {
		return result;
	}
	ESP_LOGI(tag, "%s DPI started", mode->name);
	if (attached) {
		result = log_step("Restart hook", darken_on_restart());
		if (result != ESP_OK) {
			return result;
		}
		result =
			log_step("Backlight", display_output_set_brightness(
									  console_settings().levels.brightness));
		if (result != ESP_OK) {
			return result;
		}
	}
	ESP_LOGI(tag,
			 "%s %ux%u clock=%" PRIu32
			 "Hz lanes=%u at %uMbps nominal refresh=%" PRIu32
			 "mHz Guest<=30Hz frames=%zu bytes "
			 "free PSRAM=%zu",
			 mode->name, mode->width, mode->height, pixel_clock, mode->lanes,
			 mode->lane_mbps, display_mode_millihertz(mode), claimed_bytes,
			 psram_free());
	return ESP_OK;
}

bool display_output_scanning(void) {
	return (int32_t)(atomic_load(&dma_frames) - reusable) < 0;
}

void display_output_wait_frame(unsigned int timeout_ms) {
	xSemaphoreTake(frame_done, pdMS_TO_TICKS(timeout_ms));
}

esp_err_t display_output_present(uint16_t* frame) {
	const esp_err_t result = esp_lcd_panel_draw_bitmap(
		panel, 0, 0, (int)mode->width, (int)mode->height, frame);
	if (result == ESP_OK) {
		reusable = atomic_load(&dma_frames) + 1U;
	}
	return result;
}

bool display_output_close(void) {
	if (panel) {
		esp_err_t result = esp_lcd_panel_del(panel);
		if (result != ESP_OK) {
			vTaskDelay(pdMS_TO_TICKS(PANEL_RETRY_MS));
			result = esp_lcd_panel_del(panel);
		}
		if (result != ESP_OK) {
			ESP_LOGE(
				tag,
				"Panel shutdown failed: %s. Display resources remain reserved.",
				esp_err_to_name(result));
			return false;
		}
		panel = NULL;
	}
	if (frame_done) {
		vSemaphoreDelete(frame_done);
		frame_done = NULL;
	}
	if (claimed_bytes) {
		psram_release(PSRAM_PICTURE, claimed_bytes);
		claimed_bytes = 0;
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
	if (panel_mcu) {
		(void)esp_unregister_shutdown_handler(darken_panel);
		(void)i2c_master_bus_rm_device(panel_mcu);
		panel_mcu = NULL;
	}
	i2c = NULL;
	attached = NULL;
	mode = NULL;
	return true;
}
