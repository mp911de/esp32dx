#ifndef ESP386DX_PAIRING_H
#define ESP386DX_PAIRING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	PAIRING_ADDRESS = 6,
	PAIRING_ADDRESS_TEXT = 18,
	PAIRING_NAME = 33,
	PAIRING_CODE = 17,
	PAIRING_FOUND_LIMIT = 12,
	PAIRING_PAIRED_LIMIT = 8,
	PAIRING_SENTENCE = 160,
	PAIRING_RECORD =
		PAIRING_PAIRED_LIMIT * (PAIRING_ADDRESS_TEXT + 10 + PAIRING_NAME),
	PAIRING_TIMEOUT_MS = 60000,
	PAIRING_SCAN_MS = 16000,
};

typedef enum { PAIRING_KEYBOARD, PAIRING_MOUSE, PAIRING_OTHER } PairingKind;

typedef enum {
	PAIRING_ABSENT,
	PAIRING_STARTING,
	PAIRING_LOST,
	PAIRING_IDLE,
	PAIRING_SCANNING,
	PAIRING_PAIRING,
	PAIRING_PAIRED,
	PAIRING_SILENT,
	PAIRING_REFUSED,
	PAIRING_WRONG_CODE,
	PAIRING_TIMEOUT,
	PAIRING_GONE,
	PAIRING_DIFFERENT,
	PAIRING_FULL,
	PAIRING_STATES
} PairingState;

typedef enum {
	PAIRING_PROMPT_NONE,
	PAIRING_PROMPT_PASSKEY,
	PAIRING_PROMPT_PIN,
	PAIRING_PROMPT_COMPARE
} PairingPrompt;

typedef struct {
	uint8_t address[PAIRING_ADDRESS];
	char name[PAIRING_NAME];
	PairingKind kind;
	int signal;
	bool connected;
	bool unreadable;
} PairingDevice;

typedef struct {
	PairingState state;
	PairingDevice target;
	PairingPrompt prompt;
	char code[PAIRING_CODE];
	uint64_t deadline_ms;
	PairingDevice found[PAIRING_FOUND_LIMIT];
	size_t found_count;
	PairingDevice paired[PAIRING_PAIRED_LIMIT];
	size_t paired_count;
} Pairing;

void pairing_started(Pairing* pairing, bool answers);
bool pairing_scan(Pairing* pairing, uint64_t now_ms);
void pairing_found(Pairing* pairing, const PairingDevice* device);
void pairing_scan_done(Pairing* pairing);
bool pairing_begin(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
				   uint64_t now_ms);
void pairing_prompt(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					PairingPrompt prompt, const char* code);
void pairing_finished(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					  PairingState outcome);
void pairing_connected(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					   bool connected);
bool pairing_forget(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS]);
bool pairing_confirm(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					 bool same);
bool pairing_targets(const Pairing* pairing,
					 const uint8_t address[PAIRING_ADDRESS]);
bool pairing_accepts(const Pairing* pairing,
					 const uint8_t address[PAIRING_ADDRESS]);
void pairing_unreadable(Pairing* pairing,
						const uint8_t address[PAIRING_ADDRESS]);
bool pairing_expire_if_due(Pairing* pairing, uint64_t now_ms);
void pairing_silent(Pairing* pairing);
void pairing_lost(Pairing* pairing);
void pairing_radio_recovered(Pairing* pairing);
const PairingDevice* pairing_find_paired_device(
	const Pairing* pairing, const uint8_t address[PAIRING_ADDRESS]);

size_t pairing_sanitize_name(char name[PAIRING_NAME], const char* text,
							 size_t length);
size_t pairing_format_status(const Pairing* pairing, char* text,
							 size_t capacity);
const char* pairing_state_name(PairingState state);
const char* pairing_kind_name(PairingKind kind);
PairingKind pairing_kind_of_class(uint32_t class_of_device);

void pairing_address_text(const uint8_t address[PAIRING_ADDRESS],
						  char text[PAIRING_ADDRESS_TEXT]);
bool pairing_address_parse(const char* text, uint8_t address[PAIRING_ADDRESS]);

size_t pairing_save(const Pairing* pairing, char* text, size_t capacity);
void pairing_load(Pairing* pairing, const char* text);

#endif
