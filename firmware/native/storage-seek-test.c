#define STORAGE_IO_IMPLEMENTATION
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "storage-io.h"

static unsigned extensions;
int storage_test_fseeko(FILE* file, off_t offset, int whence);

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL read-only EOF: %s\n", message);
		exit(1);
	}
}

int storage_test_fseeko(FILE* file, off_t offset, int whence) {
	struct stat details;
	if (whence == SEEK_SET && fstat(fileno(file), &details) == 0 &&
		offset > details.st_size) {
		extensions++;
		if (ftruncate(fileno(file), offset) != 0) {
			return -1;
		}
	}
	return fseeko(file, offset, whence);
}

int main(int argc, char** argv) {
	require(argc == 2, "usage: storage-seek-test WORK_DIRECTORY");
	require(storage_init(argv[1]) == 0, "initialize root");
	char path[1024];
	(void)snprintf(path, sizeof(path), "%s/seek.img", argv[1]);
	FILE* writer = storage_fopen(path, "w+b");
	require(writer != NULL, "open writer");
	unsigned char initial[64] = {0};
	require(
		storage_fwrite(initial, 1, sizeof(initial), writer) == sizeof(initial),
		"seed file");
	require(storage_fseeko(writer, 7, SEEK_SET) == 0, "position writer");
	FILE* reader = storage_fopen(path, "rb");
	const int descriptor = storage_open_existing(path, O_RDONLY);
	require(reader != NULL && descriptor >= 0, "open read-only views");
	require(storage_fseeko(reader, 100, SEEK_SET) == 0,
			"logical seek past EOF");
	unsigned char bytes[16];
	require(storage_fread(bytes, 1, sizeof(bytes), reader) == 0,
			"read beyond EOF returned bytes");
	require(storage_ftello(reader) == 100 && storage_ftello(writer) == 7,
			"EOF read changed a cursor");
	require(storage_lseek(descriptor, 100, SEEK_SET) == 100 &&
				storage_read(descriptor, bytes, sizeof(bytes)) == 0,
			"descriptor EOF read returned bytes");
	require(storage_fseeko(reader, -4, SEEK_END) == 0 &&
				storage_fread(bytes, 1, sizeof(bytes), reader) == 4,
			"read crossing EOF did not stop at file size");
	struct stat details;
	require(storage_fstat(descriptor, &details) == 0 && details.st_size == 64,
			"read-only view extended writable file");
	require(extensions == 0 && storage_ftello(writer) == 7,
			"read-only view sought writable backend beyond EOF");
	require(storage_fclose(writer) == 0 && storage_fclose(reader) == 0 &&
				storage_close(descriptor) == 0,
			"close shared handles");
	(void)puts(
		"PASS read-only EOF: FatFs-style writable seek never extends image, "
		"FILE/fd views preserve writer offset.");
	return 0;
}
