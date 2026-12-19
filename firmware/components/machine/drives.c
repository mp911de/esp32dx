#include <errno.h>
#include <string.h>

#include "machine-internal.h"
#include "storage-io.h"

const char* cdrom_folder(const char* path) {
	struct stat details;
	return path && storage_stat(path, &details) == 0 && S_ISDIR(details.st_mode)
			   ? path
			   : NULL;
}

typedef struct {
	Machine* machine;
	const char* path;
	int result;
} DiskChange;

static void change_disk(void* argument) {
	DiskChange* change = argument;
	PC* pc = change->machine->pc;
	change->result = ide_change_hd(pc->ide, 0, change->path);
}

void machine_disk_error(void* context, int writing) {
	Machine* machine = context;
	if (storage_available()) {
		machine->disk_error =
			writing ? "Disk write failed" : "Disk read failed";
		machine_core_abort();
	}
}

int machine_disk(Machine* machine, const char* path) {
	DiskChange change = {machine, path, -1};
	storage_lock();
	const int aborted = machine_guard(change_disk, &change);
	storage_unlock();
	return aborted ? -1 : change.result;
}

static int set_floppy(Machine* machine, FILE* file, bool read_write) {
	const int result =
		emulink_set_floppy(machine->pc->emulink, 0, file, read_write);
	if (result == 0) {
		machine->floppy_inserted = file != NULL;
	}
	return result;
}

int machine_floppy(Machine* machine, const char* path, bool read_write) {
	if (path == NULL) {
		return set_floppy(machine, NULL, false);
	}
	FILE* file = fopen(path, read_write ? "r+b" : "rb");
	return machine_floppy_opened(machine, file, read_write);
}

int machine_floppy_opened(Machine* machine, FILE* file, bool read_write) {
	if (file == NULL) {
		return -1;
	}
	return set_floppy(machine, file, read_write);
}

bool machine_floppy_busy(Machine* machine) {
	return emulink_floppy_busy(machine->pc->emulink, 0);
}

bool machine_floppy_dirty(Machine* machine) {
	return emulink_floppy_dirty(machine->pc->emulink, 0);
}

void machine_floppy_clean(Machine* machine) {
	emulink_floppy_clean(machine->pc->emulink, 0);
}

static int cdrom_read(void* context, uint32_t sector, uint8_t* data,
					  uint32_t count) {
	return exchange_disc_read(context, sector, data, count);
}

int machine_cdrom(Machine* machine, const char* path) {
	if (path != NULL && (path[0] == '\0' || strcmp(path, "-") == 0)) {
		path = NULL;
	}
	storage_lock();
	ExchangeDisc* disc = NULL;
	if (path != NULL) {
		struct stat details;
		if (storage_stat(path, &details) != 0) {
			storage_unlock();
			return -1;
		}
		if (S_ISDIR(details.st_mode)) {
			char error[512];
			disc = exchange_disc_open(path, error, sizeof(error));
			if (disc == NULL) {
				(void)fprintf(stderr, "%s\n", error);
				storage_unlock();
				return -1;
			}
		} else if (!S_ISREG(details.st_mode)) {
			storage_unlock();
			errno = EINVAL;
			return -1;
		}
	}
	IDEIFState* ide = machine->pc->ide2;
	const int result = disc != NULL
						   ? ide_change_cd_reader(ide, 0, cdrom_read, disc,
												  exchange_disc_sectors(disc))
						   : ide_change_cd(ide, 0, path);
	if (result != 0) {
		exchange_disc_close(disc);
		storage_unlock();
		errno = EIO;
		return -1;
	}
	exchange_disc_close(machine->cdrom);
	machine->cdrom = disc;
	storage_unlock();
	return 0;
}
