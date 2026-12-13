#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_lcd_panel_io.h"

extern const uint8_t panel5[][2], panel7[][2], panel10[];
extern const size_t panel5_count, panel7_count, panel10_bytes;

esp_err_t panel_program(esp_lcd_panel_io_handle_t io, unsigned inches);
