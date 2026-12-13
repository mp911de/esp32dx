#include "store.h"

#include <dos.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

enum { LIST_LIMIT = 500, LAST_ID = 9999 };

static unsigned highest;
static char folder[144];
static char settings[160];
static char file_buffer[CHAT_JSON_MAX + 1];

int store_init(unsigned instance, char* model) {
	char* slash;
	int length = GetModuleFileName((HINSTANCE)instance, folder, sizeof folder);
	if (length <= 0 || length >= (int)sizeof folder - 1) {
		return -1;
	}
	folder[length] = '\0';
	slash = strrchr(folder, '\\');
	if (!slash || !slash[1]) {
		return -1;
	}
	slash[1] = '\0';
	wsprintf(settings, "%sCLAUDE.INI", (LPSTR)folder);
	GetPrivateProfileString("Status", "Model", "", model, MODEL_MAX, settings);
	return 0;
}

void store_model(const char* model) {
	WritePrivateProfileString("Status", "Model", model, settings);
}

unsigned store_gateway(char* host, unsigned capacity) {
	GetPrivateProfileString("Gateway", "Host", "", host, capacity, settings);
	return GetPrivateProfileInt("Gateway", "Port", 8080, settings);
}

static void chat_path(char* path, unsigned number, const char* extension) {
	wsprintf(path, "%sCHAT%04u.%s", (LPSTR)folder, number, (LPSTR)extension);
}

static int unused(const char* path) {
	unsigned attributes;
	return _dos_getfileattr(path, &attributes) == 2;
}

unsigned store_next(void) {
	char path[160];
	unsigned i;
	for (i = 0; i < LAST_ID; i++) {
		highest = highest % LAST_ID + 1;
		chat_path(path, highest, "TXT");
		if (!unused(path)) {
			continue;
		}
		chat_path(path, highest, "BAK");
		if (unused(path)) {
			return highest;
		}
	}
	return STORE_NO_ID;
}

int store_load(unsigned number, Chat* target) {
	char path[160];
	HFILE file;
	UINT length;
	if (!number || number > LAST_ID) {
		chat_clear(target);
		return -1;
	}
	chat_path(path, number, "TXT");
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

int store_save(unsigned number, const Chat* source, int created) {
	char path[160];
	char stage[160];
	char backup[160];
	unsigned length, written, result;
	int file;
	if (!number || number > LAST_ID) {
		return -1;
	}
	chat_path(path, number, "TXT");
	chat_path(stage, number, "TMP");
	chat_path(backup, number, "BAK");
	if ((created && !unused(path)) || !unused(backup) ||
		_dos_creatnew(stage, _A_NORMAL, &file)) {
		return -1;
	}
	length = chat_write(source, file_buffer);
	result = _dos_write(file, file_buffer, length, &written);
	if (_dos_close(file) || result || written != length ||
		(!created && rename(path, backup))) {
		remove(stage);
		return -1;
	}
	if (rename(stage, path)) {
		remove(stage);
		if (!created && rename(backup, path)) {
			return -2;
		}
		return -1;
	}
	if (!created) {
		remove(backup);
	}
	return 0;
}

void store_list(void (*visit)(unsigned, const Chat*), Chat* scratch) {
	static unsigned char found_ids[LAST_ID / 8 + 1];
	unsigned count = 0;
	unsigned i;
	char pattern[160];
	struct find_t found;
	highest = 0;
	memset(found_ids, 0, sizeof found_ids);
	wsprintf(pattern, "%sCHAT????.TXT", (LPSTR)folder);
	if (_dos_findfirst(pattern, _A_NORMAL, &found) == 0) {
		do {
			unsigned number = 0;
			for (i = 4; i < 8 && found.name[i] >= '0' && found.name[i] <= '9';
				 i++) {
				number = number * 10 + (unsigned)(found.name[i] - '0');
			}
			if (i == 8 && number != 0 && found.name[i] == '.') {
				found_ids[number / 8] |= 1U << (number % 8);
				if (number > highest) {
					highest = number;
				}
			}
		} while (_dos_findnext(&found) == 0);
	}
	for (i = highest; i > 0 && count < LIST_LIMIT; i--) {
		if ((found_ids[i / 8] & (1U << (i % 8))) && !store_load(i, scratch)) {
			visit(i, scratch);
			count++;
		}
	}
}
