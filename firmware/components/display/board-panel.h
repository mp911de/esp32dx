#pragma once

#include "driver/i2c_master.h"
#include "esp_lcd_mipi_dsi.h"
#include "panel-selection.h"

esp_err_t display_panel_detect(i2c_master_bus_handle_t bus,
							   const DisplayPanel** found);
esp_err_t display_panel_init(esp_lcd_dsi_bus_handle_t dsi,
							 const DisplayPanel* panel);
esp_err_t display_panel_on(void);
esp_err_t display_panel_backlight(uint8_t duty);
void display_panel_close(void);
