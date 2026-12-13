#include "program.h"

static esp_err_t select_page(esp_lcd_panel_io_handle_t io, uint8_t page) {
	const uint8_t data[] = {0x98, 0x81, page};
	return esp_lcd_panel_io_tx_param(io, 0xff, data, sizeof data);
}

static esp_err_t send_pairs(esp_lcd_panel_io_handle_t io,
							const uint8_t pairs[][2], size_t count) {
	for (size_t i = 0; i < count; ++i) {
		const uint8_t* pair = pairs[i];
		esp_err_t result = pair[0] == 0xff ? select_page(io, pair[1])
										   : esp_lcd_panel_io_tx_param(
												 io, pair[0], pair + 1, 1);
		if (result != ESP_OK) {
			return result;
		}
	}
	esp_err_t result = select_page(io, 0);
	if (result != ESP_OK) {
		return result;
	}
	const uint8_t tear = 0;
	return esp_lcd_panel_io_tx_param(io, 0x35, &tear, 1);
}

esp_err_t panel_program(esp_lcd_panel_io_handle_t io, unsigned inches) {
	switch (inches) {
		case 5:
			return send_pairs(io, panel5, panel5_count);
		case 7:
			return send_pairs(io, panel7, panel7_count);
		case 10:
			break;
		default:
			return ESP_ERR_INVALID_ARG;
	}
	for (size_t pos = 0; pos < panel10_bytes;) {
		size_t length = panel10[pos++];
		if (!length || length > panel10_bytes - pos) {
			return ESP_ERR_INVALID_SIZE;
		}
		esp_err_t result = esp_lcd_panel_io_tx_param(
			io, panel10[pos], panel10 + pos + 1, length - 1);
		if (result != ESP_OK) {
			return result;
		}
		pos += length;
	}
	return ESP_OK;
}
