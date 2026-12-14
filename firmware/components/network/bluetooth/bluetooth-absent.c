#include "bluetooth.h"

esp_err_t bluetooth_start(InputKey* key, InputMove* move, void* context) {
	(void)key;
	(void)move;
	(void)context;
	return ESP_ERR_NOT_SUPPORTED;
}

void bluetooth_status(Pairing* snapshot) {
	*snapshot = (Pairing){.state = PAIRING_ABSENT};
}

bool bluetooth_scan(void) { return false; }

bool bluetooth_pair(const uint8_t address[PAIRING_ADDRESS]) {
	(void)address;
	return false;
}

bool bluetooth_confirm(const uint8_t address[PAIRING_ADDRESS], bool same) {
	(void)address;
	(void)same;
	return false;
}

bool bluetooth_forget(const uint8_t address[PAIRING_ADDRESS]) {
	(void)address;
	return false;
}

void bluetooth_leds(unsigned ps2_leds) { (void)ps2_leds; }

bool bluetooth_keyboard_connected(void) { return false; }

bool bluetooth_present(void) { return false; }
