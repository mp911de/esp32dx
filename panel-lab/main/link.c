#include "link.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "guard.h"
#include "hal/mipi_dsi_brg_ll.h"
#include "hal/mipi_dsi_host_ll.h"
#include "hal/mipi_dsi_phy_ll.h"

enum {
	WAIT_US = 100000,
	FIFO_WORDS = 64,
	SAMPLE_GAP_US = 50,
	LINK_ERROR_MASK = 0x800bf,
	RAW_RGB666 = 1
};

static const char* const tag = "lab";
static dsi_host_dev_t* const host = &MIPI_DSI_HOST;
static dsi_brg_dev_t* const bridge = &MIPI_DSI_BRIDGE;
static bool acks;

static bool queues_empty(void) {
	const dsi_host_cmd_pkt_status_reg_t status = {.val =
													  host->cmd_pkt_status.val};
	return status.gen_cmd_empty && status.gen_pld_w_empty;
}

static bool video_mode(void) { return host->mode_cfg.cmd_video_mode == 0; }

static bool bus_idle(void) {
	const dsi_host_phy_status_reg_t phy = {.val = host->phy_status.val};
	return queues_empty() && !host->cmd_pkt_status.gen_rd_cmd_busy &&
		   (video_mode() || (phy.phy_stopstate0lane && !phy.phy_direction));
}

static bool reply_ready(void) {
	const dsi_host_cmd_pkt_status_reg_t status = {.val =
													  host->cmd_pkt_status.val};
	return !status.gen_rd_cmd_busy && !status.gen_pld_r_empty;
}

static bool wait_for(bool (*ready)(void)) {
	const int64_t deadline = esp_timer_get_time() + WAIT_US;
	while (!ready()) {
		if (esp_timer_get_time() >= deadline) {
			return ready();
		}
	}
	return true;
}

void link_reset(bool video) {
	mipi_dsi_host_ll_power_on_off(host, false);
	mipi_dsi_host_ll_enable_video_mode(host, video);
	mipi_dsi_host_ll_power_on_off(host, true);
}

void link_bars_off(void) {
	mipi_dsi_host_ll_dpi_set_pattern_type(host, MIPI_DSI_PATTERN_NONE);
}

void link_speed(bool hs) {
	const mipi_dsi_ll_trans_speed_mode_t speed =
		hs ? MIPI_DSI_LL_TRANS_SPEED_HS : MIPI_DSI_LL_TRANS_SPEED_LP;
	mipi_dsi_host_ll_set_dcs_short_wr_speed_mode(host, 0, speed);
	mipi_dsi_host_ll_set_dcs_short_wr_speed_mode(host, 1, speed);
	mipi_dsi_host_ll_set_dcs_long_wr_speed_mode(host, speed);
	mipi_dsi_host_ll_set_dcs_short_rd_speed_mode(host, 0, speed);
	mipi_dsi_host_ll_set_mrps_speed_mode(host, speed);
	mipi_dsi_host_ll_dpi_enable_lp_command(host, !hs);
}

bool link_settle(void) { return wait_for(bus_idle); }

bool link_host_register(uint8_t offset, const uint32_t* value, uint32_t* out) {
	volatile uint32_t* const at =
		(volatile uint32_t*)host + offset / sizeof(uint32_t);
	if (offset % sizeof(uint32_t) != 0 || !guard_host(offset, *at, *at)) {
		return false;
	}
	if (value != NULL) {
		if (!guard_host(offset, *at, *value)) {
			return false;
		}
		*at = *value;
	}
	*out = *at;
	return true;
}

bool link_phy_time(uint8_t reg, const uint8_t* value, uint8_t* out) {
	if (!guard_phy(reg, value)) {
		return false;
	}
	mipi_dsi_phy_ll_write_clock(host, 1, false);
	mipi_dsi_phy_ll_write_reg_addr(host, reg);
	mipi_dsi_phy_ll_write_clock(host, 0, false);
	if (value != NULL) {
		mipi_dsi_phy_ll_write_reg_val(host, *value);
		mipi_dsi_phy_ll_write_clock(host, 1, false);
	}
	*out = (uint8_t)(host->phy_tst_ctrl1.val >> 8);
	mipi_dsi_phy_ll_write_clock(host, 0, false);
	return true;
}

void link_packed_18_bit(void) {
	host->dpi_color_coding.dpi_color_coding =
		MIPI_DSI_LL_COLOR_CODE_18BIT_CONFIG1;
	mipi_dsi_host_ll_dpi_enable_loosely18_packet(host, false);
}

void link_packed_18_bit_memory(unsigned int vsync, unsigned int vbp,
							   unsigned int height, unsigned int vfp) {
	bridge->pixel_type.raw_type = RAW_RGB666;
	mipi_dsi_host_ll_dpi_set_vertical_timing(host, vsync, vbp, height, vfp);
	mipi_dsi_brg_ll_set_vertical_timing(bridge, vsync, vbp, height, vfp);
	mipi_dsi_brg_ll_set_underrun_discard_count(bridge,
											   vsync + vbp + height + vfp);
	mipi_dsi_brg_ll_update_dpi_config(bridge);
}

size_t link_words(bool bridge_block, uint32_t* words, size_t room) {
	const volatile uint32_t* const from =
		bridge_block ? (const volatile uint32_t*)bridge
					 : (const volatile uint32_t*)host;
	const size_t all =
		(bridge_block ? sizeof(*bridge) : sizeof(*host)) / sizeof(uint32_t);
	const size_t count = all < room ? all : room;
	const size_t receive_queue =
		offsetof(dsi_host_dev_t, gen_pld_data) / sizeof(uint32_t);
	for (size_t i = 0; i < count; i++) {
		words[i] = !bridge_block && i == receive_queue ? 0 : from[i];
	}
	return count;
}

void link_acks(bool on) {
	acks = on;
	mipi_dsi_host_ll_enable_bta(host, on);
	mipi_dsi_host_ll_enable_cmd_ack(host, on);
}

static size_t drain(uint8_t* bytes, size_t size) {
	size_t used = 0;
	for (unsigned int i = 0;
		 i < FIFO_WORDS && !mipi_dsi_host_ll_gen_is_read_fifo_empty(host);
		 i++) {
		const uint32_t word = mipi_dsi_host_ll_gen_read_payload_fifo(host);
		for (unsigned int byte = 0; byte < 4 && used < size; byte++) {
			bytes[used++] = (uint8_t)(word >> (8 * byte));
		}
	}
	return used;
}

bool link_read(uint8_t reg, uint8_t* bytes, size_t size) {
	const bool video = video_mode();
	memset(bytes, 0, size);
	mipi_dsi_host_ll_enable_bta(host, true);
	mipi_dsi_host_ll_gen_set_rx_vcid(host, 0);
	bool answered = wait_for(bus_idle);
	if (answered) {
		(void)drain(NULL, 0);
		mipi_dsi_host_ll_gen_set_packet_header(
			host, 0, MIPI_DSI_DT_SET_MAXIMUM_RETURN_PKT, 0, (uint8_t)size);
		answered = wait_for(bus_idle);
	}
	if (answered) {
		mipi_dsi_host_ll_gen_set_packet_header(host, 0, MIPI_DSI_DT_DCS_READ_0,
											   0, reg);
		answered = wait_for(reply_ready) && drain(bytes, size) > 0;
	}
	if (!answered) {
		link_reset(video);
	}
	mipi_dsi_host_ll_enable_bta(host, acks);
	return answered;
}

void link_sample(LinkSample* sample) {
	*sample = (LinkSample){0};
	for (unsigned int i = 0; i < LINK_SAMPLES; i++) {
		const dsi_host_phy_status_reg_t phy = {.val = host->phy_status.val};
		sample->clock_busy += !phy.phy_stopstateclklane;
		sample->lane_busy[0] += !phy.phy_stopstate0lane;
		sample->lane_busy[1] += !phy.phy_stopstate1lane;
		sample->status = phy.val;
		esp_rom_delay_us(SAMPLE_GAP_US);
	}
	sample->host_errors = host->int_st0.val;
	sample->link_errors = host->int_st1.val;
}

bool link_faulty(const LinkSample* sample) {
	return (sample->status & 1U) == 0 || sample->host_errors != 0 ||
		   (sample->link_errors & LINK_ERROR_MASK) != 0;
}

static void add_names(uint32_t bits, const char* const names[32], char* text,
					  size_t size) {
	size_t used = strlen(text);
	for (unsigned int bit = 0; bit < 32 && used < size; bit++) {
		if ((bits >> bit) & 1U) {
			const int more =
				snprintf(text + used, size - used, "%s%s", used ? "," : "",
						 names[bit] ? names[bit] : "reserved");
			used += more > 0 ? (size_t)more : 0;
		}
	}
}

void link_describe(const LinkSample* sample, char* text, size_t size) {
	static const char* const host_names[32] = {"panel:start-of-transmission",
											   "panel:start-sync",
											   "panel:end-sync",
											   "panel:escape-entry",
											   "panel:low-power-sync",
											   "panel:timeout",
											   "panel:false-control",
											   "panel:device-specific-7",
											   "panel:ecc-corrected",
											   "panel:ecc-uncorrected",
											   "panel:checksum",
											   "panel:unknown-data-type",
											   "panel:virtual-channel",
											   "panel:length",
											   "panel:device-specific-14",
											   "panel:protocol",
											   "p4:escape-entry",
											   "p4:low-power-sync",
											   "p4:control",
											   "p4:contention-low",
											   "p4:contention-high"};
	static const char* const link_names[32] = {
		[0] = "p4:high-speed-send-timeout",
		[1] = "p4:low-power-receive-timeout",
		[2] = "p4:ecc-corrected",
		[3] = "p4:ecc-uncorrected",
		[4] = "p4:checksum",
		[5] = "p4:packet-size",
		[6] = "p4:no-end-packet",
		[7] = "p4:pixel-buffer-full",
		[8] = "p4:command-queue-full",
		[9] = "p4:payload-queue-full",
		[10] = "p4:payload-send-empty",
		[11] = "p4:payload-read-empty",
		[12] = "p4:payload-receive-full",
		[19] = "p4:pixel-buffer-empty"};
	text[0] = '\0';
	add_names(sample->host_errors, host_names, text, size);
	add_names(sample->link_errors, link_names, text, size);
	if (text[0] == '\0') {
		(void)snprintf(text, size, "none");
	}
}

bool IRAM_ATTR link_take_underrun(void) {
	if ((bridge->int_raw.val & MIPI_DSI_BRG_LL_EVENT_UNDERRUN) == 0) {
		return false;
	}
	mipi_dsi_brg_ll_clear_interrupt_status(bridge,
										   MIPI_DSI_BRG_LL_EVENT_UNDERRUN);
	return true;
}

void link_silence_underrun_interrupt(void) {
	mipi_dsi_brg_ll_enable_interrupt(bridge, MIPI_DSI_BRG_LL_EVENT_UNDERRUN,
									 false);
}

esp_err_t __wrap_esp_lcd_new_panel_io_dbi(esp_lcd_dsi_bus_handle_t bus,
										  const esp_lcd_dbi_io_config_t* config,
										  esp_lcd_panel_io_handle_t* io) {
	const esp_err_t result = __real_esp_lcd_new_panel_io_dbi(bus, config, io);
	link_acks(acks);
	return result;
}

esp_err_t __wrap_esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io,
										   int command, const void* bytes,
										   size_t size) {
	if (!wait_for(queues_empty)) {
		ESP_LOGE(tag, "DSI_WRITE_STUCK before command 0x%02x", command);
		return ESP_ERR_TIMEOUT;
	}
	const esp_err_t result =
		__real_esp_lcd_panel_io_tx_param(io, command, bytes, size);
	if (result != ESP_OK) {
		return result;
	}
	if (!wait_for(queues_empty)) {
		ESP_LOGE(tag, "DSI_WRITE_STUCK in command 0x%02x", command);
		return ESP_ERR_TIMEOUT;
	}
	return ESP_OK;
}
