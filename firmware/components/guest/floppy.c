#include "floppy.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_random.h"
#include "staging.h"
#include "storage-io.h"

typedef struct {
	char stage[FLOPPY_PATH];
	char backup[FLOPPY_PATH];
} FloppyStaging;

static bool floppy_work_dir(char* path, bool create) {
	int n = snprintf(path, FLOPPY_PATH, "%s/EDXWORK", storage_root());
	if (n < 0 || n >= FLOPPY_PATH - 16) {
		return false;
	}
	struct stat details;
#ifdef CONFIG_IDF_TARGET_LINUX
	if (lstat(path, &details) == 0 && S_ISLNK(details.st_mode)) {
		return false;
	}
#endif
	char marker[FLOPPY_PATH];
	(void)snprintf(marker, sizeof(marker), "%s/DRIVE.A", path);
	if (create && mkdir(path, 0700) == 0) {
		FILE* file = fopen(marker, "wb");
		if (file && fclose(file) == 0) {
			return true;
		}
		rmdir(path);
		return false;
	}
	return stat(marker, &details) == 0 && S_ISREG(details.st_mode);
}

void floppy_recover(void) {
	char root[FLOPPY_PATH];
	if (!storage_available() || !floppy_work_dir(root, false)) {
		return;
	}
	DIR* dir = opendir(root);
	if (!dir) {
		return;
	}
	struct dirent* item = NULL;
	while ((item = readdir(dir))) {
		const char* name = item->d_name;
		if (strlen(name) == 12 && strspn(name, "0123456789ABCDEF") == 8 &&
			strcmp(name + 8, ".TMP") == 0) {
			char path[FLOPPY_PATH];
			if (snprintf(path, sizeof(path), "%s/%s", root, name) <
				FLOPPY_PATH) {
				unlink(path);
			}
		}
	}
	closedir(dir);
}

static bool floppy_temp_path(char* path, const char* extension) {
	if (!floppy_work_dir(path, true)) {
		return false;
	}
	size_t used = strlen(path);
	(void)snprintf(path + used, FLOPPY_PATH - used, "/%08X.%s",
				   (unsigned)esp_random(), extension);
	struct stat details;
	return stat(path, &details) != 0 && errno == ENOENT;
}

static bool prepare_staging(FloppyStaging* files) {
	return floppy_temp_path(files->stage, "NEW") &&
		   floppy_temp_path(files->backup, "BAK");
}

static const char* save(Machine* machine, const Floppy* current,
						FloppyDetail* detail) {
	if (!current->owner || !machine_floppy_dirty(machine)) {
		return NULL;
	}
	FloppyStaging files;
	if (!prepare_staging(&files)) {
		return "Cannot stage floppy changes.";
	}
	const char* error =
		floppy_unpack(current->snapshot, current->backing, files.stage, detail);
	if (error) {
		return error;
	}
	bool replaced = false;
	int result =
		storage_publish(current->owner, files.stage, files.backup, &replaced);
	if (result != 0) {
		if (result != -2) {
			storage_remove_stage(files.stage);
		}
		return "Cannot publish floppy changes. Drive A remains mounted.";
	}
	machine_floppy_clean(machine);
	if (replaced && !storage_remove_stage(files.backup)) {
		return "Changes saved. Cannot remove the previous directory backup.";
	}
	return NULL;
}

static bool fork_path(Floppy* next, bool directory) {
	const char* name = strrchr(next->source, '/');
	const char* dot = directory || !name ? NULL : strrchr(name, '.');
	if (!dot) {
		dot = next->source + strlen(next->source);
	}
	int n = snprintf(next->backing, FLOPPY_PATH, "%.*s-fork%s",
					 (int)(dot - next->source), next->source, dot);
	if (n <= 0 || n >= FLOPPY_PATH || !storage_public_path(next->backing)) {
		return false;
	}
	struct stat details;
	return stat(next->backing, &details) == 0
			   ? (directory ? S_ISDIR(details.st_mode)
							: S_ISREG(details.st_mode))
			   : errno == ENOENT;
}

static const char* attach(Machine* machine, Floppy* next, bool directory,
						  FloppyDetail* detail) {
	FloppyStaging files;
	const char* source = next->source;
	if (next->fork) {
		if (!prepare_staging(&files)) {
			return "Cannot stage floppy fork.";
		}
		const char* error = floppy_copy(source, files.stage, directory, detail);
		if (error) {
			return error;
		}
		source = files.stage;
	}
	if (directory) {
		const char* error =
			floppy_temp_path(next->snapshot, next->read_write ? "IMG" : "TMP")
				? floppy_pack(source, next->snapshot, detail)
				: "Cannot create a floppy snapshot.";
		if (error) {
			if (next->fork) {
				storage_remove_stage(files.stage);
			}
			return error;
		}
	}
	bool replaced = false;
	if (next->fork) {
		int result =
			storage_publish(next->owner, files.stage, files.backup, &replaced);
		if (result != 0) {
			if (result != -2) {
				storage_remove_stage(files.stage);
			}
			if (directory) {
				storage_remove_stage(next->snapshot);
			}
			return "Cannot publish floppy fork.";
		}
	}
	int result = -1;
	if (next->fork && !directory) {
		FILE* file =
			storage_open_reserved(next->owner, next->read_write ? "r+b" : "rb");
		result = machine_floppy_opened(machine, file, next->read_write);
	} else {
		result = machine_floppy(machine, directory ? next->snapshot : source,
								next->read_write);
	}
	if (result != 0) {
		if (directory) {
			storage_remove_stage(next->snapshot);
		}
		if (next->fork) {
			if (storage_restore(next->owner, files.stage, files.backup,
								replaced) != 0) {
				return "Cannot restore the old fork. Check EDXWORK on the "
					   "SD card.";
			}
			storage_remove_stage(files.stage);
		}
		return "Cannot open floppy. Check the image size and active media.";
	}
	if (replaced) {
		storage_remove_stage(files.backup);
	}
	return NULL;
}

static const char* mount_medium(Machine* machine, const Floppy* current,
								Floppy* next, FloppyDetail* detail) {
	struct stat details;
	if (stat(next->source, &details) != 0 ||
		(!S_ISREG(details.st_mode) && !S_ISDIR(details.st_mode))) {
		return "No such floppy image or folder.";
	}
	bool directory = S_ISDIR(details.st_mode);
	if (next->fork) {
		if (!fork_path(next, directory)) {
			return "Invalid floppy fork destination.";
		}
	} else {
		memcpy(next->backing, next->source, sizeof(next->backing));
	}
	bool reuse =
		current->owner && storage_same_path(next->source, current->backing);
	StorageHold* source = NULL;
	if (next->fork || directory) {
		if (!reuse) {
			source = directory && (next->fork || !next->read_write)
						 ? storage_hold(next->source)
						 : storage_reserve(next->source);
			if (!source) {
				return "Floppy source in use.";
			}
		}
		if (next->fork) {
			next->owner = storage_reserve(next->backing);
			if (!next->owner) {
				storage_release(source);
				return "Floppy fork in use. Eject it first.";
			}
		} else if (next->read_write) {
			next->owner = reuse ? current->owner : source;
			source = NULL;
		}
	}
	const char* error = attach(machine, next, directory, detail);
	storage_release(source);
	if (error || !directory || !next->read_write) {
		if (next->owner != current->owner) {
			storage_release(next->owner);
		}
		next->owner = NULL;
	}
	return error;
}

const char* floppy_change(Machine* machine, const Floppy* current, Floppy* next,
						  FloppyDetail* detail) {
	const char* error = save(machine, current, detail);
	if (error) {
		return error;
	}
	if (next->source[0]) {
		error = mount_medium(machine, current, next, detail);
		if (error) {
			return error;
		}
	} else if (machine_floppy(machine, NULL, false) != 0) {
		return "Cannot eject floppy.";
	}
	if (current->owner != next->owner) {
		storage_release(current->owner);
	}
	if (current->snapshot[0]) {
		storage_remove_stage(current->snapshot);
	}
	return NULL;
}
