#include "capture-files.h"

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
	FRAMES = PCM_RATE * CAPTURE_SECONDS,
	LAST_NUMBER = 999999,
	NAME = 32,
	HEADER = 44
};

static void capture_name(unsigned number, char name[NAME]) {
	(void)snprintf(name, NAME, "capture-%06u.wav", number);
}

static bool capture_number(const char* name, unsigned* number) {
	char expected[NAME];
	if (sscanf(name, "capture-%6u.wav", number) != 1) {
		return false;
	}
	capture_name(*number, expected);
	return strcmp(name, expected) == 0;
}

static void capture_path(const CaptureFiles* files, unsigned number,
						 char path[CAPTURE_PATH]) {
	char name[NAME];
	capture_name(number, name);
	(void)snprintf(path, CAPTURE_PATH, "%s/%s", files->folder, name);
}

typedef struct {
	unsigned count;
	unsigned oldest;
	unsigned newest;
} Found;

static bool find(const CaptureFiles* files, unsigned from, Found* found) {
	*found = (Found){.oldest = LAST_NUMBER + 1};
	DIR* folder = opendir(files->folder);
	if (folder == NULL) {
		return false;
	}
	const struct dirent* entry = NULL;
	while ((entry = readdir(folder)) != NULL) {
		unsigned number = 0;
		if (!capture_number(entry->d_name, &number)) {
			continue;
		}
		found->count++;
		if (number >= from && number < found->oldest) {
			found->oldest = number;
		}
		if (number > found->newest) {
			found->newest = number;
		}
	}
	return closedir(folder) == 0;
}

static bool make_room(const CaptureFiles* files) {
	Found found;
	unsigned from = 0;
	while (find(files, from, &found)) {
		if (found.count < CAPTURE_FILES) {
			return true;
		}
		if (found.oldest > LAST_NUMBER) {
			return false;
		}
		char path[CAPTURE_PATH];
		capture_path(files, found.oldest, path);
		(void)unlink(path);
		from = found.oldest + 1;
	}
	return false;
}

static void put(uint8_t* at, uint32_t value, size_t bytes) {
	for (size_t i = 0; i < bytes; i++) {
		at[i] = (uint8_t)(value >> (8 * i));
	}
}

static bool write_header(FILE* file, uint32_t frames) {
	uint8_t header[HEADER] =
		"RIFF\0\0\0\0WAVEfmt \0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0data";
	const uint32_t bytes = frames * PCM_FRAME_BYTES;
	put(header + 4, bytes + HEADER - 8, 4);
	put(header + 16, 16, 4);
	put(header + 20, 1, 2);
	put(header + 22, 2, 2);
	put(header + 24, PCM_RATE, 4);
	put(header + 28, PCM_RATE * PCM_FRAME_BYTES, 4);
	put(header + 32, PCM_FRAME_BYTES, 2);
	put(header + 34, 16, 2);
	put(header + 40, bytes, 4);
	return fwrite(header, 1, sizeof(header), file) == sizeof(header);
}

static bool open_next(CaptureFiles* files) {
	char path[CAPTURE_PATH];
	if (files->next > LAST_NUMBER || !make_room(files)) {
		return false;
	}
	capture_path(files, files->next, path);
	files->file = fopen(path, "wb");
	if (files->file == NULL) {
		return false;
	}
	files->next++;
	files->frames = 0;
	return write_header(files->file, FRAMES);
}

bool capture_files_start(CaptureFiles* files, const char* root) {
	*files = (CaptureFiles){0};
	const int length = snprintf(files->folder, sizeof(files->folder),
								"%s/audio-capture", root);
	if (length < 0 || (size_t)length >= sizeof(files->folder)) {
		return false;
	}
	Found found;
	if ((mkdir(files->folder, 0775) != 0 && errno != EEXIST) ||
		!find(files, 0, &found)) {
		return false;
	}
	files->next = found.newest + 1;
	return true;
}

bool capture_files_stop(CaptureFiles* files) {
	if (files->file == NULL) {
		return true;
	}
	bool ok =
		files->frames == FRAMES || (fseek(files->file, 0, SEEK_SET) == 0 &&
									write_header(files->file, files->frames));
	ok = fclose(files->file) == 0 && ok;
	files->file = NULL;
	if (ok) {
		files->written += files->frames;
	}
	return ok;
}

bool capture_files_write(CaptureFiles* files, const int16_t* stereo,
						 size_t frames) {
	while (frames > 0) {
		if (files->file == NULL && !open_next(files)) {
			return false;
		}
		const size_t room = FRAMES - files->frames;
		const size_t part = frames < room ? frames : room;
		if (fwrite(stereo, PCM_FRAME_BYTES, part, files->file) != part) {
			return false;
		}
		files->frames += (uint32_t)part;
		stereo += part * 2;
		frames -= part;
		if (files->frames == FRAMES && !capture_files_stop(files)) {
			return false;
		}
	}
	return true;
}
