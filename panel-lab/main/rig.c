#include "rig.h"

#include <stdatomic.h>
#include <string.h>

#include "board-display.h"
#include "board-i2c.h"
#include "board-panel.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_timer.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "label.h"
#include "link.h"

enum {
	OFF_MS = 100,
	SOFT_RESET_MS = 5,
	SLEEP_OUT_WAIT_MS = 120,
	RPI_RESET_TO_SLEEP_OUT_US = 120000,
	RPI_SLEEP_OUT_WAIT_MS = 100,
	TOUCH_RESET_LOW_MS = 5,
	TOUCH_RESET_DELAY_MS = 65 + 85,
	I2C_GAP_MS = 1,
	MCU_POWER = 2,
	MCU_LIGHT = 3,
	LIGHT_ON = 0x80,
	POWER_ON_TOUCH_RESET = 0x01,
	BORDER = 8,
	GRID = 100,
	MARKER = 120,
	LABEL_SCALE = 10,
	LABEL_LEFT = 360,
	LABEL_TOP = 420,
	LABEL_MARGIN = 20
};

static const char* const tag = "lab";
static RigState state;
static const DisplayPanel* ten = &display_panels[2];
static i2c_master_bus_handle_t i2c;
static i2c_master_dev_handle_t mcu;
static i2c_master_dev_handle_t touch;
static i2c_master_dev_handle_t touch_fast;
static i2c_master_dev_handle_t slave;
static i2c_master_dev_handle_t hdmi;
static i2c_master_dev_handle_t hdmi_input;
static esp_ldo_channel_handle_t phy_power;
static esp_lcd_dsi_bus_handle_t dsi;
static esp_lcd_panel_io_handle_t io;
static esp_lcd_panel_handle_t panel;
static _Atomic uint32_t frames;
static _Atomic uint32_t underruns;

void rig_sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

const RigState* rig_state(void) { return &state; }

SetupTable rig_table(void) {
	return (SetupTable){.bytes = ten->stream, .size = ten->stream_bytes};
}

RigFrames rig_frames(void) {
	return (RigFrames){.frames = atomic_load(&frames),
					   .underruns = atomic_load(&underruns)};
}

enum { TOUCH_FAST_HZ = 1000000 };

static esp_err_t add_device_at(uint8_t address, uint32_t hz,
							   i2c_master_dev_handle_t* device) {
	const i2c_device_config_t config = {.device_address = address,
										.scl_speed_hz = hz};
	return i2c_master_bus_add_device(i2c, &config, device);
}

static esp_err_t add_device(uint8_t address, i2c_master_dev_handle_t* device) {
	const i2c_device_config_t config = {.device_address = address,
										.scl_speed_hz = DISPLAY_I2C_HZ};
	return i2c_master_bus_add_device(i2c, &config, device);
}

esp_err_t rig_start(void) {
	const esp_ldo_channel_config_t power = {.chan_id = DISPLAY_DSI_LDO_CHANNEL,
											.voltage_mv = DISPLAY_DSI_LDO_MV};
	esp_err_t result = board_i2c_start(&i2c);
	if (result == ESP_OK) {
		result = add_device(RIG_MCU, &mcu);
	}
	if (result == ESP_OK) {
		result = add_device(RIG_TOUCH, &touch);
	}
	if (result == ESP_OK) {
		result = add_device_at(RIG_TOUCH, TOUCH_FAST_HZ, &touch_fast);
	}
	if (result == ESP_OK) {
		result = add_device(RIG_SLAVE, &slave);
	}
	if (result == ESP_OK) {
		result = add_device(RIG_HDMI, &hdmi);
	}
	if (result == ESP_OK) {
		result = add_device(RIG_HDMI_INPUT, &hdmi_input);
	}
	if (result == ESP_OK) {
		result = esp_ldo_acquire_channel(&power, &phy_power);
	}
	return result;
}

bool rig_probe(uint8_t address) {
	return i2c_master_probe(i2c, address, 50) == ESP_OK;
}

static i2c_master_dev_handle_t device(uint8_t address) {
	return address == RIG_MCU	  ? mcu
		   : address == RIG_TOUCH ? touch
		   : address == RIG_SLAVE ? slave
								  : NULL;
}

esp_err_t rig_touch_burst(const uint8_t* bytes, size_t size, unsigned int seconds,
						  uint32_t* sent) {
	const int64_t end = esp_timer_get_time() + (int64_t)seconds * 1000000;
	esp_err_t result = ESP_OK;
	*sent = 0;
	while (result == ESP_OK && esp_timer_get_time() < end) {
		result = i2c_master_transmit(touch_fast, bytes, size, 50);
		*sent += result == ESP_OK;
	}
	return result;
}

esp_err_t rig_i2c_write(uint8_t address, const uint8_t* bytes, size_t size) {
	i2c_master_dev_handle_t const target = device(address);
	if (target == NULL) {
		return ESP_ERR_NOT_FOUND;
	}
	const esp_err_t result = i2c_master_transmit(target, bytes, size, 50);
	if (result == ESP_OK && address == RIG_MCU && size == 2 &&
		bytes[0] == MCU_LIGHT) {
		state.light = bytes[1] & 0x1fU;
	}
	rig_sleep_ms(I2C_GAP_MS);
	return result;
}

esp_err_t rig_i2c_read(uint8_t address, uint8_t* bytes, size_t size) {
	i2c_master_dev_handle_t const target = device(address);
	memset(bytes, 0, size);
	if (target == NULL) {
		return ESP_ERR_NOT_FOUND;
	}
	const esp_err_t result = i2c_master_receive(target, bytes, size, 50);
	rig_sleep_ms(I2C_GAP_MS);
	return result;
}

esp_err_t rig_hdmi_read(uint8_t address, uint8_t reg, uint8_t* value) {
	return i2c_master_transmit_receive(
		address == RIG_HDMI ? hdmi : hdmi_input, &reg, 1, value, 1, 50);
}

esp_err_t rig_hdmi_write(uint8_t reg, uint8_t value) {
	const uint8_t bytes[] = {reg, value};
	return i2c_master_transmit(hdmi, bytes, sizeof(bytes), 50);
}

esp_err_t rig_light(uint8_t level) {
	const uint8_t bytes[] = {MCU_LIGHT,
							 level > 0 ? (uint8_t)(LIGHT_ON | level) : 0};
	return rig_i2c_write(RIG_MCU, bytes, sizeof(bytes));
}

esp_err_t rig_touch_reset(void) {
	static const uint8_t low[] = {MCU_POWER, POWER_ON_TOUCH_RESET};
	static const uint8_t high[] = {MCU_POWER, RIG_TOUCH_RELEASED};
	esp_err_t result = rig_i2c_write(RIG_MCU, low, sizeof(low));
	rig_sleep_ms(TOUCH_RESET_LOW_MS);
	if (result == ESP_OK) {
		result = rig_i2c_write(RIG_MCU, high, sizeof(high));
	}
	rig_sleep_ms(TOUCH_RESET_DELAY_MS);
	return result;
}

bool rig_touch_packet(uint8_t bytes[TOUCH_PACKET_BYTES]) {
	return rig_i2c_read(RIG_TOUCH, bytes, TOUCH_PACKET_BYTES) == ESP_OK;
}

esp_err_t rig_touch_info(uint8_t version[RIG_TOUCH_VERSION],
						 uint8_t info[RIG_TOUCH_INFO]) {
	static const uint8_t data_control[] = {0xf6, 0x22};
	static const uint8_t protocol[] = {0x22};
	static const uint8_t all_info[] = {0x2f};
	static const uint8_t data_length[] = {0xf2, 0x00, 0x03};
	esp_err_t done =
		rig_i2c_write(RIG_TOUCH, data_control, sizeof(data_control));
	if (done == ESP_OK) {
		done = rig_i2c_write(RIG_TOUCH, protocol, sizeof(protocol));
	}
	if (done == ESP_OK) {
		done = rig_i2c_read(RIG_TOUCH, version, RIG_TOUCH_VERSION);
	}
	if (done == ESP_OK) {
		done = rig_i2c_write(RIG_TOUCH, all_info, sizeof(all_info));
	}
	if (done == ESP_OK) {
		done = rig_i2c_read(RIG_TOUCH, info, RIG_TOUCH_INFO);
	}
	if (done == ESP_OK) {
		done = rig_i2c_write(RIG_TOUCH, data_length, sizeof(data_length));
	}
	return done;
}

void rig_video_stop(void) {
	if (panel != NULL) {
		link_reset(false);
		(void)esp_lcd_panel_del(panel);
		panel = NULL;
	}
	state.video_on = false;
}

void rig_bus_close(void) {
	rig_video_stop();
	if (io != NULL) {
		(void)esp_lcd_panel_io_del(io);
		io = NULL;
	}
	if (dsi != NULL) {
		(void)esp_lcd_del_dsi_bus(dsi);
		dsi = NULL;
	}
	state.bus_open = false;
}

void rig_off(void) {
	static const uint8_t power_off[] = {MCU_POWER, 0};
	(void)rig_light(0);
	(void)rig_i2c_write(RIG_MCU, power_off, sizeof(power_off));
	rig_bus_close();
	display_panel_close();
	state.powered = false;
	rig_sleep_ms(OFF_MS);
}

esp_err_t rig_power_on(void) {
	const DisplayPanel* detected = NULL;
	const esp_err_t powered = display_panel_detect(i2c, &detected);
	if (powered != ESP_OK) {
		display_panel_close();
		return powered;
	}
	state.powered = true;
	state.light = 0;
	if (detected == NULL || detected->stream == NULL) {
		ESP_LOGE(tag, "POWER the detected panel has no 10.1 inch setup table");
		return ESP_ERR_NOT_SUPPORTED;
	}
	ten = detected;
	return ESP_OK;
}

esp_err_t rig_bus_open(BusSpec spec) {
	const esp_lcd_dsi_bus_config_t bus = {
		.bus_id = 0,
		.num_data_lanes = (uint8_t)spec.lanes,
		.lane_bit_rate_mbps = (float)spec.mbps,
		.flags.clock_lane_force_hs = spec.clock_hs};
	const esp_lcd_dbi_io_config_t commands = {.lcd_cmd_bits = 8,
											  .lcd_param_bits = 8};
	esp_err_t made = esp_lcd_new_dsi_bus(&bus, &dsi);
	if (made == ESP_OK) {
		made = esp_lcd_new_panel_io_dbi(dsi, &commands, &io);
	}
	if (made != ESP_OK) {
		rig_bus_close();
		return made;
	}
	link_acks(true);
	state.bus = spec;
	state.bus_open = true;
	return ESP_OK;
}

esp_err_t rig_send(int command, const uint8_t* params, size_t size) {
	const esp_err_t sent = esp_lcd_panel_io_tx_param(io, command, params, size);
	if (sent != ESP_OK) {
		ESP_LOGE(tag, "SETUP command 0x%02x failed: %s", command,
				 esp_err_to_name(sent));
	}
	return sent;
}

static esp_err_t send_table(void) {
	for (size_t at = 0; at < ten->stream_bytes;) {
		const uint8_t length = ten->stream[at];
		if (length == 0 || at + 1U + length > ten->stream_bytes) {
			return ESP_ERR_INVALID_SIZE;
		}
		const uint8_t* const bytes = ten->stream + at + 1;
		const esp_err_t sent = rig_send(bytes[0], bytes + 1, length - 1U);
		if (sent != ESP_OK) {
			return sent;
		}
		at += 1U + length;
	}
	return ESP_OK;
}

esp_err_t rig_setup(ResetTiming reset, const uint8_t* colmod) {
	static const uint8_t page0[] = {0x5a, 0xa5, 0x00};
	static const uint8_t zero = 0x00;
	esp_err_t sent = rig_send(0xff, page0, sizeof(page0));
	const int64_t reset_at = esp_timer_get_time();
	if (sent == ESP_OK) {
		sent = rig_send(0x01, NULL, 0);
	}
	rig_sleep_ms(SOFT_RESET_MS);
	if (sent == ESP_OK) {
		sent = send_table();
	}
	if (sent == ESP_OK && colmod != NULL) {
		sent = rig_send(0x3a, colmod, 1);
	}
	if (sent != ESP_OK) {
		return sent;
	}
	if (reset == RESET_5MS) {
		sent = rig_send(0x11, NULL, 0);
		rig_sleep_ms(SLEEP_OUT_WAIT_MS);
	} else {
		const int64_t remaining =
			reset_at + RPI_RESET_TO_SLEEP_OUT_US - esp_timer_get_time();
		if (remaining > 0) {
			rig_sleep_ms((uint32_t)((remaining + 999) / 1000));
		}
		sent = rig_send(0x11, &zero, 1);
		rig_sleep_ms(RPI_SLEEP_OUT_WAIT_MS);
	}
	ESP_LOGI(tag, "SETUP sent: soft reset, %zu table bytes, 0x3a %s, sleep out%s",
			 ten->stream_bytes, colmod != NULL ? "sent" : "not sent",
			 reset == RESET_5MS ? " without parameter, 120 ms"
								: " 00 at 120 ms after soft reset, 100 ms");
	return sent;
}

static bool IRAM_ATTR frame_complete(esp_lcd_panel_handle_t completed,
									 esp_lcd_dpi_panel_event_data_t* event,
									 void* context) {
	(void)completed;
	(void)event;
	(void)context;
	atomic_fetch_add(&frames, 1);
	if (link_take_underrun()) {
		atomic_fetch_add(&underruns, 1);
	}
	return false;
}

static void draw_frame(uint8_t* bytes, const VideoSpec* video) {
	const unsigned int width = video->width;
	const unsigned int height = video->height;
	for (unsigned int y = 0; y < height; y++) {
		for (unsigned int x = 0; x < width; x++) {
			const bool left = x < MARKER;
			const bool right = x >= width - MARKER;
			const bool top = y < MARKER;
			const bool bottom = y >= height - MARKER;
			const bool border = x < BORDER || x >= width - BORDER ||
								y < BORDER || y >= height - BORDER;
			const bool grid = x % GRID == 0 || y % GRID == 0;
			const uint32_t color = border				? 0xffffff
								   : left && top	  ? 0xff0000
								   : right && top	  ? 0x00ff00
								   : left && bottom	  ? 0x0000ff
								   : right && bottom  ? 0xffff00
								   : grid			  ? 0x808080
													  : 0x181818;
			spec_pack(video->format, bytes, (size_t)y * width + x, color);
		}
	}
}

static void draw_ramp(uint8_t* bytes, const VideoSpec* video) {
	static const uint32_t bands[] = {0x010101, 0x010000, 0x000100, 0x000001};
	const unsigned int band_width = video->width / 4;
	for (unsigned int y = 0; y < video->height; y++) {
		const uint32_t level = y * 256U / video->height;
		for (unsigned int x = 0; x < video->width; x++) {
			spec_pack(video->format, bytes, (size_t)y * video->width + x,
					  level * bands[x / band_width % 4]);
		}
	}
}

static void draw_label(uint8_t* bytes, const VideoSpec* video) {
	LabelText text;
	label_text(text, video, state.bus.mbps);
	const unsigned int wide =
		LABEL_COLUMNS * LABEL_CELL_X * LABEL_SCALE + 2 * LABEL_MARGIN;
	const unsigned int high =
		LABEL_LINES * LABEL_CELL_Y * LABEL_SCALE + 2 * LABEL_MARGIN;
	if (LABEL_TOP + high > video->width || LABEL_LEFT + wide > video->height) {
		return;
	}
	for (unsigned int v = 0; v < high; v++) {
		for (unsigned int u = 0; u < wide; u++) {
			const bool ink =
				u >= LABEL_MARGIN && v >= LABEL_MARGIN &&
				label_ink(text, (u - LABEL_MARGIN) / LABEL_SCALE,
						  (v - LABEL_MARGIN) / LABEL_SCALE);
			const size_t y = video->height - 1U - LABEL_LEFT - u;
			spec_pack(video->format, bytes, y * video->width + LABEL_TOP + v,
					  ink ? 0xffffff : 0);
		}
	}
}

static esp_err_t start_host_pattern(Pattern pattern) {
	const esp_err_t made = esp_lcd_dpi_panel_set_pattern(
		panel, pattern == PATTERN_BARS	  ? MIPI_DSI_PATTERN_BAR_VERTICAL
			   : pattern == PATTERN_HBARS ? MIPI_DSI_PATTERN_BAR_HORIZONTAL
										  : MIPI_DSI_PATTERN_BER_VERTICAL);
	if (made == ESP_OK) {
		link_reset(true);
	}
	return made;
}

static esp_err_t start_memory_picture(const VideoSpec* video) {
	const size_t bytes =
		(size_t)video->width * video->height * spec_bits(video->format) / 8;
	void* pixels = NULL;
	esp_err_t made = esp_lcd_dpi_panel_get_frame_buffer(panel, 1, &pixels);
	if (made != ESP_OK) {
		return made;
	}
	if (video->pattern == PATTERN_WHITE) {
		memset(pixels, 0xff, bytes);
	} else if (video->pattern == PATTERN_RAMP) {
		draw_ramp(pixels, video);
	} else {
		draw_frame(pixels, video);
	}
	if (video->pattern != PATTERN_WHITE) {
		draw_label(pixels, video);
	}
	made = esp_cache_msync(
		pixels, bytes,
		ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	if (made == ESP_OK) {
		link_bars_off();
		made = esp_lcd_panel_init(panel);
		link_silence_underrun_interrupt();
	}
	return made;
}

esp_err_t rig_video_start(VideoSpec video) {
	const bool packed = video.format == FORMAT_666 && spec_from_memory(&video);
	const unsigned int memory_lines =
		packed ? video.height * 18U / 16U : video.height;
	const lcd_color_format_t color = video.format == FORMAT_565 || packed
										 ? LCD_COLOR_FMT_RGB565
										 : LCD_COLOR_FMT_RGB888;
	const esp_lcd_dpi_panel_config_t config = {
		.dpi_clk_src = spec_source_hz(video.clock_hz) == 160000000U
						   ? MIPI_DSI_DPI_CLK_SRC_PLL_F160M
						   : MIPI_DSI_DPI_CLK_SRC_PLL_F240M,
		.dpi_clock_freq_mhz = (float)video.clock_hz / 1000000.0F,
		.in_color_format = color,
		.out_color_format = color,
		.num_fbs = 1,
		.video_burst_type =
			video.mode == MODE_BURST	? MIPI_DSI_VIDEO_BURST_WITH_SYNC_PULSES
			: video.mode == MODE_PULSES ? MIPI_DSI_VIDEO_NON_BURST_WITH_SYNC_PULSES
										: MIPI_DSI_VIDEO_NON_BURST_WITH_SYNC_EVENTS,
		.video_timing = {.h_size = video.width,
						 .v_size = memory_lines,
						 .hsync_back_porch = video.hbp,
						 .hsync_pulse_width = video.hsync,
						 .hsync_front_porch = video.hfp,
						 .vsync_back_porch = video.vbp,
						 .vsync_pulse_width = video.vsync,
						 .vsync_front_porch = video.vfp},
		.flags.disable_frame_ack = !video.frame_ack};
	const esp_lcd_dpi_panel_event_callbacks_t callbacks = {
		.on_frame_buf_complete = frame_complete};
	atomic_store(&frames, 0);
	atomic_store(&underruns, 0);
	esp_err_t made = esp_lcd_new_panel_dpi(dsi, &config, &panel);
	if (made == ESP_OK) {
		made = esp_lcd_dpi_panel_register_event_callbacks(panel, &callbacks,
														  NULL);
	}
	if (made == ESP_OK && video.format == FORMAT_666) {
		link_packed_18_bit();
	}
	if (made == ESP_OK && packed) {
		link_packed_18_bit_memory(video.vsync, video.vbp, video.height,
								  video.vfp);
	}
	if (made == ESP_OK) {
		made = spec_from_memory(&video) ? start_memory_picture(&video)
										: start_host_pattern(video.pattern);
	}
	if (made != ESP_OK) {
		rig_video_stop();
		return made;
	}
	state.video = video;
	state.video_on = true;
	return ESP_OK;
}
