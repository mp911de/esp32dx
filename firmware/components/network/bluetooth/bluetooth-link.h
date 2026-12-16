#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "input.h"
#include "pairing.h"

typedef enum { LINK_ABSENT, LINK_SILENT, LINK_READY } LinkStart;
typedef enum { LINK_FAILED, LINK_HEARTBEAT } LinkEvent;

LinkStart link_start(void);
uint64_t link_now_ms(void);
bool link_scan(void);
void link_scan_stop(void);
bool link_pair(const uint8_t address[PAIRING_ADDRESS], PairingKind kind);
bool link_confirm(const uint8_t address[PAIRING_ADDRESS], bool same);
void link_cancel(const uint8_t address[PAIRING_ADDRESS]);
void link_forget(const uint8_t address[PAIRING_ADDRESS]);
void link_leds(const uint8_t address[PAIRING_ADDRESS], uint8_t report);
bool link_bonded(const uint8_t address[PAIRING_ADDRESS]);
void link_load(char* text, size_t capacity);
void link_save(const char* text);

void bluetooth_found(const PairingDevice* device);
void bluetooth_scan_done(void);
bool bluetooth_prompt(const uint8_t address[PAIRING_ADDRESS],
					  PairingPrompt prompt, const char* code);
void bluetooth_finished(const uint8_t address[PAIRING_ADDRESS],
						PairingState outcome);
void bluetooth_authenticated(const uint8_t address[PAIRING_ADDRESS]);
void bluetooth_protocol(const uint8_t address[PAIRING_ADDRESS], bool boot);
void bluetooth_transport(LinkEvent event);
bool bluetooth_connected(const uint8_t address[PAIRING_ADDRESS], bool connected,
						 const InputDevice* device,
						 const InputKeyboardSetup* setup);
void bluetooth_report(const uint8_t address[PAIRING_ADDRESS], PairingKind usage,
					  uint8_t report_id, const uint8_t* data, size_t length);
