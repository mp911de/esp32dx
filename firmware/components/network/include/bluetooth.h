#ifndef ESP386DX_BLUETOOTH_H
#define ESP386DX_BLUETOOTH_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "input.h"
#include "pairing.h"

esp_err_t bluetooth_start(InputKey* key, InputMove* move, void* context);
void bluetooth_status(Pairing* snapshot);
bool bluetooth_scan(void);
bool bluetooth_pair(const uint8_t address[PAIRING_ADDRESS]);
bool bluetooth_confirm(const uint8_t address[PAIRING_ADDRESS], bool same);
bool bluetooth_forget(const uint8_t address[PAIRING_ADDRESS]);
void bluetooth_leds(unsigned ps2_leds);
bool bluetooth_keyboard_connected(void);
bool bluetooth_present(void);

#endif
