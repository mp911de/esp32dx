#include <CommonCrypto/CommonDigest.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board-panel.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "freertos/task.h"

#ifdef NDEBUG
#error Panel tests require assertions
#endif

static struct {
	unsigned ms, probe_ms, select_ms, power_ms, sleep_ms, reset_ms;
	unsigned probes, misses, touch, writes, fail_write, commands, fail_command;
	bool device, channel, fail_add, fail_id, fail_open, timeout;
	uint8_t reg, registers[4], packets[4096];
	size_t bytes;
} bus;

void panel_log(const char* tag, const char* message, ...) {
	(void)tag;
	(void)message;
}

void vTaskDelay(TickType_t ticks) { bus.ms += ticks; }

esp_err_t i2c_master_probe(void* handle, uint16_t address, int timeout) {
	assert(handle == &bus && timeout > 0);
	if (address == 0x45) {
		assert(!bus.probes || bus.ms - bus.probe_ms >= 100);
		bus.probe_ms = bus.ms;
		if (++bus.probes <= bus.misses) {
			return bus.timeout ? ESP_ERR_TIMEOUT : ESP_ERR_NOT_FOUND;
		}
		return ESP_OK;
	}
	assert(address == 0x41 || address == 0x5d);
	assert(bus.registers[2] == 3 && bus.ms - bus.power_ms >= 50);
	if (bus.timeout) {
		return ESP_ERR_TIMEOUT;
	}
	return bus.touch & (address == 0x41 ? 2 : 1) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t i2c_master_bus_add_device(void* handle,
									const i2c_device_config_t* config,
									void** out) {
	assert(handle == &bus && !bus.device);
	assert(config->device_address == 0x45 && config->scl_speed_hz == 100000);
	if (bus.fail_add) {
		return ESP_ERR_TIMEOUT;
	}
	bus.device = true;
	*out = &bus.device;
	return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(void* device) {
	assert(bus.device && device == &bus.device);
	assert(!bus.registers[2] && !bus.registers[3]);
	bus.device = false;
	return ESP_OK;
}

esp_err_t i2c_master_transmit(void* device, const uint8_t* data, size_t count,
							  int timeout) {
	assert(bus.device && device == &bus.device && timeout > 0);
	assert(count == 1 || count == 2);
	bus.reg = data[0];
	assert(bus.reg >= 1 && bus.reg <= 3);
	if (count == 1) {
		bus.select_ms = bus.ms;
		return ESP_OK;
	}
	assert(bus.reg != 1);
	if (++bus.writes == bus.fail_write) {
		return ESP_ERR_TIMEOUT;
	}
	if (bus.reg == 2) {
		assert(bus.registers[3] == 0);
		if (data[1]) {
			assert(data[1] == 3 && bus.registers[2] == 0);
			assert(bus.ms - bus.power_ms >= 20);
		}
		bus.power_ms = bus.ms;
	}
	bus.registers[bus.reg] = data[1];
	return ESP_OK;
}

esp_err_t i2c_master_receive(void* device, uint8_t* data, size_t count,
							 int timeout) {
	assert(bus.device && device == &bus.device && timeout > 0 && count == 1);
	assert(bus.ms - bus.select_ms >= 6);
	if (bus.reg == 1 && bus.fail_id) {
		return ESP_ERR_TIMEOUT;
	}
	*data = bus.registers[bus.reg];
	return ESP_OK;
}

esp_err_t esp_lcd_new_panel_io_dbi(void* dsi,
								   const esp_lcd_dbi_io_config_t* config,
								   void** out) {
	assert(dsi == &bus.channel && !bus.channel);
	assert(config->lcd_cmd_bits == 8 && config->lcd_param_bits == 8);
	if (bus.fail_open) {
		return ESP_ERR_TIMEOUT;
	}
	bus.channel = true;
	*out = &bus.channel;
	return ESP_OK;
}

esp_err_t esp_lcd_panel_io_del(void* io) {
	assert(io == &bus.channel && bus.channel);
	bus.channel = false;
	return ESP_OK;
}

esp_err_t esp_lcd_panel_io_tx_param(void* io, int cmd, const void* data,
									size_t count) {
	assert(bus.channel && io == &bus.channel);
	assert(bus.registers[2] == 3);
	assert(count < 255 && cmd >= 0 && cmd <= 255);
	assert(bus.bytes + 2 + count <= sizeof bus.packets);
	if (++bus.commands == bus.fail_command) {
		return ESP_ERR_TIMEOUT;
	}
	if (bus.reset_ms) {
		assert(bus.ms - bus.reset_ms >= 5);
	}
	if (!count && cmd == 1) {
		bus.reset_ms = bus.ms;
	}
	if (!count && cmd == 0x11) {
		bus.sleep_ms = bus.ms;
	}
	bus.packets[bus.bytes++] = count + 1;
	bus.packets[bus.bytes++] = cmd;
	if (count) {
		memcpy(bus.packets + bus.bytes, data, count);
		bus.bytes += count;
	}
	return ESP_OK;
}

static void close_panel(void) {
	display_panel_close();
	assert(!bus.device && !bus.channel);
	display_panel_close();
	memset(&bus, 0, sizeof bus);
}

static const DisplayPanel* detect(unsigned id, unsigned touch) {
	bus.registers[1] = id;
	bus.registers[2] = 3;
	bus.registers[3] = 0xff;
	bus.touch = touch;
	const DisplayPanel* panel = NULL;
	assert(display_panel_detect(&bus, &panel) == ESP_OK && panel);
	assert(bus.probes == bus.misses + 1);
	assert(bus.registers[2] == 3 && bus.registers[3] == 0);
	assert(panel->touch == (touch >= 2 ? 0x41 : 0x5d));
	static const struct {
		const char* size;
		unsigned width, height, hfp, hsync, hbp, vfp, vsync, vbp, rate, frames;
	} modes[] = {{"5 inch", 720, 1280, 110, 2, 105, 100, 2, 100, 1000, 2},
				 {"7 inch", 720, 1280, 239, 33, 50, 20, 2, 30, 1000, 2},
				 {"10.1 inch", 1200, 1920, 28, 10, 30, 238, 4, 28, 1200, 1}};
	unsigned row = touch >= 2 ? 2 : (id % 16 == 8 || id % 16 == 9) ? 0 : 1;
	const DisplayMode* mode = &panel->mode;
	char name[48];
	snprintf(name, sizeof name, "Touch Display 2 %s", modes[row].size);
	assert(strcmp(mode->name, name) == 0);
	assert(mode->width == modes[row].width &&
		   mode->height == modes[row].height);
	assert(mode->hfp == modes[row].hfp && mode->hsync == modes[row].hsync &&
		   mode->hbp == modes[row].hbp);
	assert(mode->vfp == modes[row].vfp && mode->vsync == modes[row].vsync &&
		   mode->vbp == modes[row].vbp);
	assert(mode->clock_hz == 80000000 && mode->lanes == 2 &&
		   mode->lane_mbps == modes[row].rate);
	assert(mode->frames == modes[row].frames &&
		   mode->rotation == DISPLAY_ROTATION_90);
	unsigned pixels = (mode->width + mode->hfp + mode->hsync + mode->hbp) *
					  (mode->height + mode->vfp + mode->vsync + mode->vbp);
	assert(display_mode_millihertz(mode) == 80000000000ULL / pixels);
	assert(display_mode_lane_need_mbps(mode) == 960);
	return panel;
}

static void detection(void) {
	const DisplayMode empty = {0};
	assert(display_mode_millihertz(&empty) == 0);
	assert(display_mode_lane_need_mbps(&empty) == 0);
	for (unsigned touch = 0; touch < 4; touch++) {
		for (unsigned id = 0; id <= 255; id++) {
			bus.misses = id % 20;
			detect(id, touch);
			close_panel();
		}
	}
	bus.timeout = true;
	bus.misses = 19;
	detect(8, 0);
	close_panel();
	const DisplayPanel* panel = NULL;
	for (unsigned timeout = 0; timeout < 2; timeout++) {
		bus.timeout = timeout;
		bus.misses = 20;
		assert(display_panel_detect(&bus, &panel) == ESP_ERR_NOT_FOUND &&
			   !panel);
		assert(bus.probes == 20 && !bus.device);
		close_panel();
	}
	for (unsigned fault = 1; fault <= 5; fault++) {
		bus.fail_add = fault == 4;
		bus.fail_id = fault == 5;
		bus.fail_write = fault;
		assert(display_panel_detect(&bus, &panel) == ESP_ERR_TIMEOUT && !panel);
		close_panel();
	}
}

static void check_digest(FILE* file) {
	uint8_t digest[CC_SHA256_DIGEST_LENGTH];
	CC_SHA256(bus.packets, (CC_LONG)bus.bytes, digest);
	char expected[65], actual[65];
	assert(fscanf(file, "%64s", expected) == 1);
	for (size_t i = 0; i < sizeof digest; i++) {
		snprintf(actual + i * 2, 3, "%02x", digest[i]);
	}
	if (strcmp(actual, expected)) {
		fprintf(stderr, "DSI packet digest %s, expected %s\n", actual,
				expected);
		abort();
	}
}

static unsigned exercise(FILE* file, unsigned id, unsigned touch) {
	const DisplayPanel* panel = detect(id, touch);
	assert(display_panel_init(&bus.channel, panel) == ESP_OK);
	assert(bus.sleep_ms && bus.ms - bus.sleep_ms >= 120);
	assert(display_panel_on() == ESP_OK);
	check_digest(file);
	const unsigned commands = bus.commands;
	for (unsigned duty = 0; duty <= 255; duty++) {
		assert(display_panel_backlight(duty) == ESP_OK);
		assert(bus.registers[3] == (duty ? 128 + duty % 128 : 0));
	}
	bus.fail_write = bus.writes + 1;
	assert(display_panel_backlight(0) == ESP_ERR_TIMEOUT);
	close_panel();

	for (unsigned fault = 0; fault <= commands; fault++) {
		panel = detect(id, touch);
		bus.fail_open = fault == 0;
		bus.fail_command = fault;
		esp_err_t result = display_panel_init(&bus.channel, panel);
		if (fault == commands) {
			assert(result == ESP_OK);
			result = display_panel_on();
		}
		assert(result == ESP_ERR_TIMEOUT && bus.commands == fault);
		close_panel();
	}
	return commands;
}

int main(int argc, char** argv) {
	assert(argc == 2);
	FILE* file = fopen(argv[1], "r");
	assert(file);
	detection();
	unsigned commands = exercise(file, 8, 1);
	commands += exercise(file, 0, 1);
	commands += exercise(file, 0, 2);
	char extra;
	assert(fscanf(file, " %c", &extra) == EOF);
	fclose(file);
	printf(
		"Panel tests passed, 1024 detection cases, 768 brightness cases, %u "
		"DSI faults\n",
		commands);
}
