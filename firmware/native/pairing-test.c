#include "pairing.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(const char* name, int condition) {
	printf("%s %s\n", condition ? "ok  " : "FAIL", name);
	failures += !condition;
}

static void says(const char* name, const Pairing* pairing, const char* wanted) {
	char sentence[PAIRING_SENTENCE];
	(void)pairing_format_status(pairing, sentence, sizeof(sentence));
	if (strcmp(sentence, wanted) != 0) {
		printf("FAIL %s\n  wanted: %s\n  got:    %s\n", name, wanted, sentence);
		failures++;
	} else {
		printf("ok   %s: %s\n", name, sentence);
	}
}

static const uint8_t KEYBOARD[PAIRING_ADDRESS] = {0x5C, 0xF3, 0x70, 0, 0, 1};
static const uint8_t MOUSE[PAIRING_ADDRESS] = {0x5C, 0xF3, 0x70, 0, 0, 2};
static const uint8_t STRANGER[PAIRING_ADDRESS] = {0x5C, 0xF3, 0x70, 0, 0, 9};

static Pairing scanned(void) {
	Pairing pairing = {.state = PAIRING_STARTING};
	pairing_started(&pairing, true);
	(void)pairing_scan(&pairing, 0);
	PairingDevice keyboard = {.kind = PAIRING_KEYBOARD, .signal = -48};
	memcpy(keyboard.address, KEYBOARD, PAIRING_ADDRESS);
	(void)snprintf(keyboard.name, sizeof(keyboard.name), "Travel keyboard");
	PairingDevice mouse = {.kind = PAIRING_MOUSE, .signal = -61};
	memcpy(mouse.address, MOUSE, PAIRING_ADDRESS);
	pairing_found(&pairing, &keyboard);
	pairing_found(&pairing, &mouse);
	(void)snprintf(mouse.name, sizeof(mouse.name), "Desk mouse");
	mouse.signal = -55;
	pairing_found(&pairing, &mouse);
	return pairing;
}

static void starting(void) {
	Pairing pairing = {0};
	says("a Device without a Radio module", &pairing,
		 "No Radio module is connected, so Bluetooth is off.");
	check("nothing starts a search without a Radio module",
		  !pairing_scan(&pairing, 0) && pairing.state == PAIRING_ABSENT);
	pairing.state = PAIRING_STARTING;
	says("a Radio module that has not answered yet", &pairing,
		 "The Radio module is starting.");
	check("no search while the Radio module starts",
		  !pairing_scan(&pairing, 0));
	pairing_started(&pairing, false);
	says("a Radio module that never answers", &pairing,
		 "The Radio module does not answer.");
	pairing = (Pairing){.state = PAIRING_STARTING};
	pairing_started(&pairing, true);
	says("a Radio module that answered", &pairing,
		 "Search to find keyboards and mice nearby.");
}

static void scanning(void) {
	Pairing pairing = scanned();
	says("a running search", &pairing,
		 "Searching. Put your keyboard or mouse in pairing mode.");
	check("a second search waits for the first", !pairing_scan(&pairing, 0));
	check("a device found twice is listed once, with the later name and signal",
		  pairing.found_count == 2 &&
			  strcmp(pairing.found[1].name, "Desk mouse") == 0 &&
			  pairing.found[1].signal == -55);
	pairing_scan_done(&pairing);
	check("the search ends and keeps what it found",
		  pairing.state == PAIRING_IDLE && pairing.found_count == 2);
	Pairing unnamed = {.state = PAIRING_SCANNING};
	PairingDevice silent = {.kind = PAIRING_OTHER};
	memcpy(silent.address, STRANGER, PAIRING_ADDRESS);
	pairing_found(&unnamed, &silent);
	check("a device without a name shows its address",
		  strcmp(unnamed.found[0].name, "5C:F3:70:00:00:09") == 0);
}

static void passkey(void) {
	Pairing pairing = scanned();
	check("pairing may start while the search still runs",
		  pairing_begin(&pairing, KEYBOARD, 1000));
	check("a device that was not found cannot be paired",
		  !pairing_begin(&pairing, STRANGER, 1000));
	says("pairing before the stack asks for anything", &pairing,
		 "Pairing with Travel keyboard.");
	pairing_scan_done(&pairing);
	check("the end of the search does not end the pairing",
		  pairing.state == PAIRING_PAIRING);
	pairing_prompt(&pairing, MOUSE, PAIRING_PROMPT_PASSKEY, "111111");
	check("a prompt for another device is ignored", pairing.code[0] == '\0');
	pairing_prompt(&pairing, KEYBOARD, PAIRING_PROMPT_PASSKEY, "028491");
	says("a keyboard that asks for a passkey", &pairing,
		 "Type this passkey on Travel keyboard, then press Enter.");
	check("the passkey is kept to show", strcmp(pairing.code, "028491") == 0);
	pairing_finished(&pairing, KEYBOARD, PAIRING_WRONG_CODE);
	says("a wrong passkey", &pairing,
		 "Travel keyboard did not accept the passkey. Pair again for a new "
		 "one.");
	check("the passkey is gone after the failure", pairing.code[0] == '\0');
	check("pairing again after a wrong passkey",
		  pairing_begin(&pairing, KEYBOARD, 2000));
	pairing_prompt(&pairing, KEYBOARD, PAIRING_PROMPT_PASSKEY, "730112");
	pairing_connected(&pairing, KEYBOARD, true);
	pairing_finished(&pairing, KEYBOARD, PAIRING_PAIRED);
	says("a keyboard that took the passkey", &pairing,
		 "Travel keyboard is paired.");
	check("the paired keyboard is listed as connected and left the found list",
		  pairing.paired_count == 1 && pairing.paired[0].connected &&
			  pairing.paired[0].kind == PAIRING_KEYBOARD &&
			  pairing.found_count == 1);
	pairing_finished(&pairing, KEYBOARD, PAIRING_REFUSED);
	check("a late result after pairing changes nothing",
		  pairing.state == PAIRING_PAIRED);
}

static void pin_and_just_works(void) {
	Pairing pairing = scanned();
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_prompt(&pairing, KEYBOARD, PAIRING_PROMPT_PIN, "4417");
	says("a keyboard with legacy pairing", &pairing,
		 "Type this PIN on Travel keyboard, then press Enter.");
	pairing_finished(&pairing, KEYBOARD, PAIRING_WRONG_CODE);
	says("a wrong PIN", &pairing,
		 "Travel keyboard did not accept the PIN. Pair again for a new one.");
	(void)pairing_begin(&pairing, MOUSE, 0);
	pairing_finished(&pairing, MOUSE, PAIRING_WRONG_CODE);
	says("an authentication failure without a code to type", &pairing,
		 "Desk mouse refused to pair.");
	(void)pairing_begin(&pairing, MOUSE, 0);
	pairing_connected(&pairing, MOUSE, true);
	pairing_finished(&pairing, MOUSE, PAIRING_PAIRED);
	says("a mouse that pairs at once", &pairing, "Desk mouse is paired.");
}

static void failures_of_pairing(void) {
	Pairing pairing = scanned();
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_finished(&pairing, KEYBOARD, PAIRING_REFUSED);
	says("a refusal", &pairing, "Travel keyboard refused to pair.");
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_finished(&pairing, KEYBOARD, PAIRING_TIMEOUT);
	says("a device that never answers the page", &pairing,
		 "Travel keyboard did not answer. Put it in pairing mode and pair "
		 "again.");
	check("a late connect after the timeout is not accepted",
		  !pairing_accepts(&pairing, KEYBOARD));
	(void)pairing_begin(&pairing, KEYBOARD, 5000);
	check("the pairing in progress accepts its own connect only",
		  pairing_accepts(&pairing, KEYBOARD) &&
			  !pairing_accepts(&pairing, MOUSE));
	check("no deadline before 60 s",
		  !pairing_expire_if_due(&pairing, 5000 + PAIRING_TIMEOUT_MS - 1));
	check("a pairing without any answer for 60 s is overdue",
		  pairing_expire_if_due(&pairing, 5000 + PAIRING_TIMEOUT_MS));
	says("a device that never answered during pairing", &pairing,
		 "Travel keyboard did not answer. Put it in pairing mode and pair "
		 "again.");
	check("the deadline is reported once",
		  !pairing_expire_if_due(&pairing, 99999999));
	(void)pairing_scan(&pairing, 1000);
	check("a search without its end for 16 s is overdue",
		  !pairing_expire_if_due(&pairing, 1000 + PAIRING_SCAN_MS - 1) &&
			  pairing_expire_if_due(&pairing, 1000 + PAIRING_SCAN_MS) &&
			  pairing.state == PAIRING_IDLE);
	pairing = scanned();
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_connected(&pairing, KEYBOARD, false);
	says("a device that went away during pairing", &pairing,
		 "Travel keyboard went away. Bring it closer and pair again.");
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_finished(&pairing, KEYBOARD, PAIRING_GONE);
	says("a link that dropped during authentication", &pairing,
		 "Travel keyboard went away. Bring it closer and pair again.");
	(void)pairing_scan(&pairing, 0);
	pairing_silent(&pairing);
	says("a Radio module that stopped answering", &pairing,
		 "The Radio module does not answer.");
	check("a search may be tried again after the Radio module was silent",
		  pairing_scan(&pairing, 0));
}

static void lost(void) {
	Pairing pairing = scanned();
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_finished(&pairing, KEYBOARD, PAIRING_PAIRED);
	pairing_lost(&pairing);
	says("a Radio module whose transport failed", &pairing,
		 "The Radio module stopped working. Restart the Device to use "
		 "Bluetooth again. USB keyboards and mice keep working.");
	check("a lost Radio module disconnects every paired device",
		  !pairing.paired[0].connected);
	check("no search starts after the Radio module was lost",
		  !pairing_scan(&pairing, 0));
	pairing_silent(&pairing);
	pairing_radio_recovered(&pairing);
	check("silence and answers do not undo a lost Radio module",
		  pairing.state == PAIRING_LOST);
}

static void paired_list(void) {
	Pairing pairing = scanned();
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_finished(&pairing, KEYBOARD, PAIRING_PAIRED);
	(void)pairing_begin(&pairing, MOUSE, 0);
	pairing_finished(&pairing, MOUSE, PAIRING_PAIRED);
	pairing_connected(&pairing, MOUSE, false);
	check("a paired mouse that was switched off stays paired, not connected",
		  pairing.paired_count == 2 && !pairing.paired[1].connected);
	pairing_connected(&pairing, MOUSE, true);
	check("the mouse reconnects after its power cycle",
		  pairing.paired[1].connected);
	(void)pairing_scan(&pairing, 0);
	PairingDevice again = {.kind = PAIRING_MOUSE};
	memcpy(again.address, MOUSE, PAIRING_ADDRESS);
	pairing_found(&pairing, &again);
	check("a paired device is not listed as found", pairing.found_count == 0);
	pairing_scan_done(&pairing);
	char record[PAIRING_RECORD];
	(void)pairing_save(&pairing, record, sizeof(record));
	check("the record names each paired device",
		  strcmp(record,
				 "5C:F3:70:00:00:01 keyboard Travel keyboard\n"
				 "5C:F3:70:00:00:02 mouse Desk mouse\n") == 0);
	Pairing restarted = {.state = PAIRING_STARTING};
	pairing_load(&restarted, record);
	pairing_started(&restarted, true);
	check("a restart keeps the paired list, all disconnected",
		  restarted.paired_count == 2 &&
			  strcmp(restarted.paired[1].name, "Desk mouse") == 0 &&
			  restarted.paired[1].kind == PAIRING_MOUSE &&
			  !restarted.paired[0].connected);
	check("forget removes the device",
		  pairing_forget(&restarted, KEYBOARD) && restarted.paired_count == 1 &&
			  !pairing_forget(&restarted, KEYBOARD));
	Pairing broken = {0};
	pairing_load(&broken, "garbage\n5C:F3:70:00:00:02 mouse\nZZ mouse x\n");
	check("a damaged record keeps what it can read",
		  broken.paired_count == 1 &&
			  strcmp(broken.paired[0].name, "5C:F3:70:00:00:02") == 0);
}

static void comparison(void) {
	Pairing pairing = scanned();
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_prompt(&pairing, KEYBOARD, PAIRING_PROMPT_COMPARE, "481516");
	says("a device that asks to compare numbers", &pairing,
		 "Choose Same if Travel keyboard shows this number too.");
	check("the number is kept to show", strcmp(pairing.code, "481516") == 0);
	check("an answer for another device is refused",
		  !pairing_confirm(&pairing, MOUSE, true));
	check("Same is accepted for the device being paired",
		  pairing_confirm(&pairing, KEYBOARD, true));
	says("pairing goes on after Same", &pairing,
		 "Pairing with Travel keyboard.");
	check("a second answer is refused",
		  !pairing_confirm(&pairing, KEYBOARD, true));
	(void)pairing_begin(&pairing, KEYBOARD, 0);
	pairing_prompt(&pairing, KEYBOARD, PAIRING_PROMPT_COMPARE, "271828");
	check("Different is accepted", pairing_confirm(&pairing, KEYBOARD, false));
	says("numbers that differ", &pairing,
		 "Travel keyboard showed a different number, so it is not paired.");
	pairing_finished(&pairing, KEYBOARD, PAIRING_PAIRED);
	check("a success after Different is ignored and the device is not paired",
		  pairing.state == PAIRING_DIFFERENT && pairing.paired_count == 0 &&
			  !pairing_accepts(&pairing, KEYBOARD));
}

static void full_list(void) {
	Pairing pairing = {.state = PAIRING_IDLE};
	for (uint8_t index = 0; index < PAIRING_PAIRED_LIMIT; index++) {
		pairing.paired[index] =
			(PairingDevice){.address = {1, 2, 3, 4, 5, index}};
	}
	pairing.paired_count = PAIRING_PAIRED_LIMIT;
	(void)pairing_scan(&pairing, 0);
	PairingDevice ninth = {.address = {9, 9, 9, 9, 9, 9}};
	(void)snprintf(ninth.name, sizeof(ninth.name), "Ninth mouse");
	pairing_found(&pairing, &ninth);
	check("a ninth pairing is refused before anything is opened",
		  !pairing_begin(&pairing, ninth.address, 0) &&
			  pairing.state == PAIRING_FULL);
	says("a full list", &pairing,
		 "The Device keeps 8 paired devices. Forget one to pair Ninth mouse.");
	check("forgetting one makes room",
		  pairing_forget(&pairing, pairing.paired[0].address) &&
			  pairing_begin(&pairing, ninth.address, 0));
}

static void names(void) {
	char name[PAIRING_NAME];
	const char chinese[] =
		"\xe9\x94\xae\xe7\x9b\x98\xe9\x94\xae\xe7\x9b\x98"
		"\xe9\x94\xae\xe7\x9b\x98\xe9\x94\xae\xe7\x9b\x98"
		"\xe9\x94\xae\xe7\x9b\x98\xe9\x94\xae";
	check("eleven Chinese characters are cut to ten whole ones",
		  pairing_sanitize_name(name, chinese, sizeof(chinese) - 1) == 30 &&
			  memcmp(name, chinese, 30) == 0);
	check("invalid bytes and control characters are dropped",
		  pairing_sanitize_name(name,
					   "K\xff"
					   "ey\x01"
					   "b\xc3",
					   7) == 4 &&
			  strcmp(name, "Keyb") == 0);
	check("an overlong form and a surrogate are dropped",
		  pairing_sanitize_name(name,
					   "\xc0\xaf"
					   "A\xed\xa0\x80",
					   6) == 1 &&
			  strcmp(name, "A") == 0);
	check("a 32-character name stays whole",
		  pairing_sanitize_name(name, "Wireless Keyboard K380 Grey Edit", 32) == 32);
	check("a name with umlauts stays whole",
		  pairing_sanitize_name(name, "Tastatur f\xc3\xbcr B\xc3\xbcro", 19) == 19);
}

static void class_and_address(void) {
	check("Class of Device 0x2540 is a keyboard",
		  pairing_kind_of_class(0x2540) == PAIRING_KEYBOARD);
	check("Class of Device 0x2580 is a mouse",
		  pairing_kind_of_class(0x2580) == PAIRING_MOUSE);
	check("Class of Device 0x25C0, a combo, is a keyboard",
		  pairing_kind_of_class(0x25C0) == PAIRING_KEYBOARD);
	check("Class of Device 0x240404, headphones, is other",
		  pairing_kind_of_class(0x240404) == PAIRING_OTHER);
	uint8_t address[PAIRING_ADDRESS];
	check("an address reads back",
		  pairing_address_parse("5c:F3:70:00:00:01", address) &&
			  memcmp(address, KEYBOARD, PAIRING_ADDRESS) == 0);
	check("a malformed address is refused",
		  !pairing_address_parse("5C:F3:70:00:00", address) &&
			  !pairing_address_parse("5C-F3-70-00-00-01", address));
}

int main(void) {
	starting();
	scanning();
	passkey();
	pin_and_just_works();
	failures_of_pairing();
	lost();
	paired_list();
	comparison();
	full_list();
	names();
	class_and_address();
	printf(failures ? "pairing-test FAILED\n" : "pairing-test passed\n");
	return failures ? 1 : 0;
}
