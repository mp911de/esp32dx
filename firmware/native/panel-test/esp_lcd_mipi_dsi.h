#pragma once

#include <stddef.h>

#include "esp_err.h"

typedef void* esp_lcd_dsi_bus_handle_t;
typedef void* esp_lcd_panel_io_handle_t;
typedef struct {
	int lcd_cmd_bits, lcd_param_bits;
} esp_lcd_dbi_io_config_t;
esp_err_t esp_lcd_new_panel_io_dbi(esp_lcd_dsi_bus_handle_t,
								   const esp_lcd_dbi_io_config_t*,
								   esp_lcd_panel_io_handle_t*);
