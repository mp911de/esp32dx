#include "store.h"

#include <dos.h>
#include <string.h>
#include <windows.h>

enum { CHATS_MAX = 500 };

static unsigned highest;
static char folder[144];
static char settings[160];
static char file_buffer[CHAT_JSON_MAX + 1];

void store_init(unsigned instance, char* model) {
	char* slash;
	GetModuleFileName((HINSTANCE)instance, folder, sizeof folder);
	slash = strrchr(folder, '\\');
	slash[1] = '\0';
	wsprintf(settings, "%sCLAUDE.INI", (LPSTR)folder);
	GetPrivateProfileString("Status", "Model", "", model, MODEL_MAX, settings);
}

void store_model(const char* model) {
	WritePrivateProfileString("Status", "Model", model, settings);
}

unsigned store_gateway(char* host, unsigned capacity) {
	GetPrivateProfileString("Gateway", "Host", "", host, capacity, settings);
	return GetPrivateProfileInt("Gateway", "Port", 8080, settings);
}

unsigned store_next(void) { return ++highest; }

static void chat_path(char* path, unsigned number) {
	wsprintf(path, "%sCHAT%04u.TXT", (LPSTR)folder, number);
}

int store_load(unsigned number, Chat* target) {
	char path[160];
	HFILE file;
	UINT length;
	chat_path(path, number);
	file = _lopen(path, READ);
	if (file == HFILE_ERROR) {
		chat_clear(target);
		return -1;
	}
	length = _lread(file, file_buffer, CHAT_JSON_MAX + 1);
	_lclose(file);
	if (length > CHAT_JSON_MAX || chat_read(target, file_buffer, length) != 0 ||
		target->count % 2 != 0) {
		chat_clear(target);
		return -1;
	}
	return 0;
}

int store_save(unsigned number, const Chat* source) {
	char path[160];
	unsigned length = chat_write(source, file_buffer);
	HFILE file;
	UINT written;
	chat_path(path, number);
	file = _lcreat(path, 0);
	if (file == HFILE_ERROR) {
		return -1;
	}
	written = _lwrite(file, file_buffer, length);
	return _lclose(file) == HFILE_ERROR || written != length ? -1 : 0;
}

void store_list(void (*visit)(unsigned, const Chat*), Chat* scratch) {
	static unsigned numbers[CHATS_MAX];
	unsigned count = 0;
	unsigned i;
	char pattern[160];
	struct find_t found;
	wsprintf(pattern, "%sCHAT????.TXT", (LPSTR)folder);
	if (_dos_findfirst(pattern, _A_NORMAL, &found) == 0) {
		do {
			unsigned number = 0;
			for (i = 4; i < 8 && found.name[i] >= '0' && found.name[i] <= '9';
				 i++) {
				number = number * 10 + (unsigned)(found.name[i] - '0');
			}
			if (i == 8 && number != 0 && count < CHATS_MAX) {
				unsigned at = count++;
				while (at > 0 && numbers[at - 1] < number) {
					numbers[at] = numbers[at - 1];
					at--;
				}
				numbers[at] = number;
			}
		} while (_dos_findnext(&found) == 0);
	}
	for (i = 0; i < count; i++) {
		store_load(numbers[i], scratch);
		visit(numbers[i], scratch);
	}
	highest = count ? numbers[0] : 0;
}
