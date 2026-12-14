#pragma once

#include "floppy-image.h"
#include "machine.h"
#include "storage.h"

enum { FLOPPY_PATH = 384 };

typedef struct {
	char source[FLOPPY_PATH];
	char backing[FLOPPY_PATH];
	char snapshot[FLOPPY_PATH];
	bool read_write;
	bool fork;
	StorageHold* owner;
} Floppy;

const char* floppy_change(Machine* machine, const Floppy* current, Floppy* next,
						  FloppyDetail* detail);
void floppy_recover(void);
