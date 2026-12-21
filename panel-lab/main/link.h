#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"

enum { LINK_SAMPLES = 100, LINK_WORDS = 101 };

typedef struct {
	uint32_t host_errors;
	uint32_t link_errors;
	uint32_t status;
	unsigned int clock_busy;
	unsigned int lane_busy[2];
} LinkSample;

void link_reset(bool video);
void link_bars_off(void);
void link_acks(bool on);
void link_speed(bool hs);
bool link_settle(void);
bool link_host_register(uint8_t offset, const uint32_t* value, uint32_t* out);
bool link_phy_time(uint8_t reg, const uint8_t* value, uint8_t* out);
void link_packed_18_bit(void);
void link_packed_18_bit_memory(unsigned int vsync, unsigned int vbp,
							   unsigned int height, unsigned int vfp);
size_t link_words(bool bridge_block, uint32_t* words, size_t room);
bool link_read(uint8_t reg, uint8_t* bytes, size_t size);
void link_sample(LinkSample* sample);
bool link_faulty(const LinkSample* sample);
void link_describe(const LinkSample* sample, char* text, size_t size);
bool link_take_underrun(void);
void link_silence_underrun_interrupt(void);

esp_err_t __real_esp_lcd_new_panel_io_dbi(esp_lcd_dsi_bus_handle_t bus,
										  const esp_lcd_dbi_io_config_t* config,
										  esp_lcd_panel_io_handle_t* io);
esp_err_t __wrap_esp_lcd_new_panel_io_dbi(esp_lcd_dsi_bus_handle_t bus,
										  const esp_lcd_dbi_io_config_t* config,
										  esp_lcd_panel_io_handle_t* io);
esp_err_t __real_esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io,
										   int command, const void* bytes,
										   size_t size);
esp_err_t __wrap_esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io,
										   int command, const void* bytes,
										   size_t size);
