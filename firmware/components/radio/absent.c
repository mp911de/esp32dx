#include "radio.h"

esp_err_t radio_bluetooth_start(InputKey* key, InputMove* move, void* context) {
	(void)key;
	(void)move;
	(void)context;
	return ESP_ERR_NOT_SUPPORTED;
}

void radio_bluetooth_status(Pairing* snapshot) {
	*snapshot = (Pairing){.state = PAIRING_ABSENT};
}

bool radio_bluetooth_scan(void) { return false; }

bool radio_bluetooth_pair(const uint8_t address[PAIRING_ADDRESS]) {
	(void)address;
	return false;
}

bool radio_bluetooth_confirm(const uint8_t address[PAIRING_ADDRESS],
							 bool same) {
	(void)address;
	(void)same;
	return false;
}

bool radio_bluetooth_forget(const uint8_t address[PAIRING_ADDRESS]) {
	(void)address;
	return false;
}

void radio_bluetooth_leds(unsigned ps2_leds) { (void)ps2_leds; }

bool radio_bluetooth_keyboard(void) { return false; }

bool radio_present(void) { return false; }
