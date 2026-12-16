#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "capture-files.h"
#include "sound.h"

enum { FRAMES = SOUND_RATE * CAPTURE_SECONDS, PART = 4096, HEADER = 44 };

static char root[256];
static uint32_t sent;

static void require(bool ok, const char* claim) {
	if (!ok) {
		(void)fprintf(stderr, "FAIL capture: %s\n", claim);
		exit(1);
	}
}

static void path_of(unsigned number, char path[512]) {
	(void)snprintf(path, 512, "%s/audio-capture/capture-%06u.wav", root,
				   number);
}

static unsigned count(void) {
	char folder[512];
	(void)snprintf(folder, sizeof(folder), "%s/audio-capture", root);
	DIR* entries = opendir(folder);
	require(entries != NULL, "the folder exists");
	unsigned found = 0;
	const struct dirent* entry = NULL;
	while ((entry = readdir(entries)) != NULL) {
		found += strncmp(entry->d_name, "capture-", 8) == 0;
	}
	(void)closedir(entries);
	return found;
}

static void feed(CaptureFiles* files, uint32_t frames) {
	static int16_t block[PART * 2];
	while (frames > 0) {
		const uint32_t part = frames < PART ? frames : PART;
		for (uint32_t i = 0; i < part; i++, sent++) {
			block[i * 2] = (int16_t)(sent & 0xffff);
			block[i * 2 + 1] = (int16_t)(sent >> 16);
		}
		require(capture_files_write(files, block, part), "a write succeeds");
		require(count() <= CAPTURE_FILES, "never more than 10 captures");
		frames -= part;
	}
}

static uint32_t verify(unsigned number, uint32_t first) {
	char path[512];
	path_of(number, path);
	FILE* file = fopen(path, "rb");
	require(file != NULL, "a kept capture opens");
	uint8_t header[HEADER];
	require(fread(header, 1, HEADER, file) == HEADER, "a capture has a header");
	uint32_t bytes = 0;
	for (unsigned i = 0; i < 4; i++) {
		bytes |= (uint32_t)header[40 + i] << (8 * i);
	}
	uint32_t frames = 0;
	int16_t frame[2];
	while (fread(frame, sizeof(frame), 1, file) == 1) {
		const uint32_t value = (uint16_t)frame[0] | (uint32_t)(uint16_t)frame[1]
														<< 16;
		require(value == first + frames, "every frame follows the one before");
		frames++;
	}
	(void)fclose(file);
	require(bytes == frames * CAPTURE_FRAME_BYTES,
			"the header names the length of the sound");
	return first + frames;
}

int main(int argc, char** argv) {
	if (argc != 2) {
		(void)fprintf(stderr, "Usage: capture-test EMPTY_FOLDER\n");
		return 2;
	}
	(void)snprintf(root, sizeof(root), "%s", argv[1]);
	CaptureFiles files;
	require(capture_files_start(&files, root), "recording starts");
	char own[512];
	(void)snprintf(own, sizeof(own), "%s/audio-capture/notes.txt", root);
	FILE* mine = fopen(own, "wb");
	require(mine != NULL && fclose(mine) == 0, "a note of the owner is made");
	feed(&files, 24 * FRAMES + FRAMES / 2);
	require(capture_files_stop(&files), "recording stops");
	require(count() == CAPTURE_FILES, "10 captures stay");
	uint32_t next = 15 * FRAMES;
	for (unsigned number = 16; number <= 25; number++) {
		next = verify(number, next);
	}
	require(next == sent, "the last capture ends with the last frame");
	require(capture_files_start(&files, root), "recording starts again");
	const uint32_t again = sent;
	feed(&files, FRAMES + 7);
	require(capture_files_stop(&files), "recording stops again");
	require(verify(27, verify(26, again)) == sent,
			"a second recording continues the numbers");
	require(count() == CAPTURE_FILES, "10 captures stay after two recordings");
	require(access(own, F_OK) == 0, "a file of the owner stays");
	char path[512];
	path_of(17, path);
	require(access(path, F_OK) != 0, "the oldest captures are gone");
	(void)snprintf(root, sizeof(root), "%s/notes.txt", argv[1]);
	mine = fopen(root, "wb");
	require(mine != NULL && fclose(mine) == 0, "a file is made");
	require(!capture_files_start(&files, root), "a root that is a file fails");
	(void)printf(
		"ok   the last 10 captures of 10 s stay, without a lost or repeated "
		"frame, and no other file is touched\n");
	return 0;
}
