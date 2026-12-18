#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "storage-io.h"

static void require(bool condition, const char* message) {
	if (!condition) {
		(void)fprintf(stderr, "FAIL storage reader: %s (%s)\n", message,
					  strerror(errno));
		exit(1);
	}
}

static void write_image(const char* path) {
	FILE* file = fopen(path, "wb");
	require(file != NULL && fwrite("0123456789", 1, 10, file) == 10 &&
				fclose(file) == 0,
			"write an image");
}

static void hides(const char* folder) {
	static const struct {
		const char* path;
		bool public;
	} cases[] = {{"/temp", true},
				 {"/temp/https", true},
				 {"/docs/temp/http", true},
				 {"/temp/http", false},
				 {"//temp//http", false},
				 {"/TEMP/HTTP/uploads/a.part", false}};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char path[1024];
		(void)snprintf(path, sizeof(path), "%s%s", folder, cases[i].path);
		require(storage_public_path(path) == cases[i].public, cases[i].path);
	}
}

static void cuts(const char* path) {
	const int file = open(path, O_RDWR | O_APPEND);
	struct stat details;
	require(file >= 0 && ftruncate(file, 4) == 0 && write(file, "ab", 2) == 2 &&
				fsync(file) == 0 && fstat(file, &details) == 0 &&
				details.st_size == 6 && close(file) == 0,
			"cut a file back and go on at its end");
}

int main(int count, char** arguments) {
	require(count == 2 && storage_init(arguments[1]) == 0, "open the folder");
	char image[1024];
	char other[1024];
	char bytes[4];
	(void)snprintf(image, sizeof(image), "%s/disk.img", arguments[1]);
	(void)snprintf(other, sizeof(other), "%s/other.img", arguments[1]);
	write_image(image);
	write_image(other);
	hides(arguments[1]);
	const int plain = open(image, O_RDONLY);
	require(plain >= 0 && fopen(image, "r+b") == NULL && errno == EBUSY,
			"a plain reader keeps the Guest out");
	require(close(plain) == 0, "close the plain reader");
	StorageReader* reader = storage_reader_open(image);
	StorageReader* second = storage_reader_open(other);
	require(reader != NULL && second != NULL &&
				storage_reader_read(reader, 3, bytes, 4) == 4 &&
				memcmp(bytes, "3456", 4) == 0 &&
				storage_reader_read(reader, 7, bytes, 3) == 3 &&
				memcmp(bytes, "789", 3) == 0 &&
				storage_reader_read(reader, 1, bytes, 1) == 1 &&
				bytes[0] == '1',
			"read at offsets");
	require(open(image, O_RDWR) < 0 && errno == EBUSY,
			"a File explorer writer does not stop a download");
	FILE* guest = fopen(image, "r+b");
	require(guest != NULL, "the Guest start takes the image from a download");
	require(storage_writing(image) && !storage_writing(other),
			"the Guest holds only its image");
	require(storage_reader_read(reader, 0, bytes, 4) == -1 &&
				errno == ECANCELED,
			"the download is cancelled");
	require(storage_reader_read(second, 0, bytes, 4) == 4,
			"another download goes on");
	storage_reader_close(reader);
	storage_reader_close(second);
	StorageReader* inside = storage_reader_open(image);
	require(inside != NULL && storage_reader_read(inside, 0, bytes, 4) == 4,
			"a file inside the running image can be read");
	require(fclose(guest) == 0, "the Guest stops");
	guest = fopen(image, "r+b");
	require(guest != NULL,
			"the Guest starts again while a file inside is read");
	require(storage_reader_read(inside, 0, bytes, 4) == -1 &&
				errno == ECANCELED,
			"that read is cancelled");
	storage_reader_close(inside);
	require(fclose(guest) == 0 && !storage_writing(image),
			"the Guest stops again");
	cuts(other);
	(void)printf(
		"ok   a Guest start takes the image from a download, a File explorer "
		"writer does not, temp/http is private\n");
	return 0;
}
