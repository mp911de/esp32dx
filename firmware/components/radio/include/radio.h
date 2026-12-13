#ifndef ESP386DX_RADIO_H
#define ESP386DX_RADIO_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "input.h"
#include "pairing.h"

esp_err_t radio_bluetooth_start(InputKey* key, InputMove* move, void* context);
void radio_bluetooth_status(Pairing* snapshot);
bool radio_bluetooth_scan(void);
bool radio_bluetooth_pair(const uint8_t address[PAIRING_ADDRESS]);
bool radio_bluetooth_confirm(const uint8_t address[PAIRING_ADDRESS], bool same);
bool radio_bluetooth_forget(const uint8_t address[PAIRING_ADDRESS]);
void radio_bluetooth_leds(unsigned ps2_leds);
bool radio_bluetooth_keyboard(void);
bool radio_present(void);

#endif
