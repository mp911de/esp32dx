#pragma once

#include "machine.h"
#include "storage.h"

enum { FLOPPY_PATH = 384, FLOPPY_ERROR = 160 };

typedef struct {
	char source[FLOPPY_PATH];
	char backing[FLOPPY_PATH];
	char snapshot[FLOPPY_PATH];
	bool read_write;
	bool fork;
	StorageHold* owner;
} Floppy;

bool floppy_change(Machine* machine, const Floppy* current, Floppy* next,
				   char* error);
void floppy_recover(void);
