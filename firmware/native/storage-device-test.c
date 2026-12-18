#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#define STORAGE_IO_IMPLEMENTATION
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "storage-io.h"

enum { IMAGE_BYTES = 4096, PICOLIBC_COOKIE = 0x4ff3a000 };

typedef struct {
	FILE* file;
	FILE* stream;
	char path[1024];
	bool writable;
} Image;

static Image images[4];

int storage_test_fileno(FILE* stream);
uint32_t storage_device_offset(void* image);
bool storage_device_present(void);
bool storage_device_inserted(void);
bool storage_device_path(const char* relative);
void storage_device_space(uint64_t* total_bytes, uint64_t* free_bytes);
FILE* storage_device_fopen(const char* path, const char* relative,
						   const char* mode, void** image);
ssize_t storage_device_transfer(void* image, void* data, size_t size,
								bool writing);
off_t storage_device_seek(void* image, off_t offset, int whence);

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL storage device: %s (%s)\n", message,
					  strerror(errno));
		exit(1);
	}
}

int storage_test_fileno(FILE* stream) {
	for (size_t index = 0; index < sizeof(images) / sizeof(*images); index++) {
		if (images[index].stream == stream) {
			return PICOLIBC_COOKIE;
		}
	}
	return fileno(stream);
}

uint32_t storage_device_offset(void* image) {
	return (uint32_t)ftello(((Image*)image)->file);
}

bool storage_device_present(void) { return true; }

bool storage_device_inserted(void) { return true; }

bool storage_device_path(const char* relative) { return relative != NULL; }

void storage_device_space(uint64_t* total_bytes, uint64_t* free_bytes) {
	*total_bytes = 0;
	*free_bytes = 0;
}

int storage_device_start(void) { return 0; }

static int image_read(void* cookie, char* data, int size) {
	return (int)fread(data, 1, (size_t)size, ((Image*)cookie)->file);
}

static int image_write(void* cookie, const char* data, int size) {
	return (int)fwrite(data, 1, (size_t)size, ((Image*)cookie)->file);
}

static fpos_t image_seek(void* cookie, fpos_t offset, int whence) {
	FILE* file = ((Image*)cookie)->file;
	return fseeko(file, offset, whence) == 0 ? ftello(file) : -1;
}

static int image_close(void* cookie) {
	Image* image = cookie;
	const int result = fclose(image->file);
	memset(image, 0, sizeof(*image));
	return result;
}

FILE* storage_device_fopen(const char* path, const char* relative,
						   const char* mode, void** image_out) {
	(void)relative;
	*image_out = NULL;
	if (mode[0] != 'r') {
		return fopen(path, mode);
	}
	Image* image = NULL;
	for (size_t index = 0; index < sizeof(images) / sizeof(*images); index++) {
		if (images[index].stream != NULL &&
			strcasecmp(images[index].path, path) == 0) {
			errno = EBUSY;
			return NULL;
		}
		if (image == NULL && images[index].stream == NULL) {
			image = &images[index];
		}
	}
	require(image != NULL, "free FatFs stand-in slot");
	image->writable = strchr(mode, '+') != NULL;
	image->file = fopen(path, mode);
	if (image->file == NULL) {
		return NULL;
	}
	(void)snprintf(image->path, sizeof(image->path), "%s", path);
	image->stream =
		funopen(image, image_read, image->writable ? image_write : NULL,
				image_seek, image_close);
	*image_out = image;
	return image->stream;
}

ssize_t storage_device_transfer(void* image, void* data, size_t size,
								bool writing) {
	return writing ? image_write(image, data, (int)size)
				   : image_read(image, data, (int)size);
}

off_t storage_device_seek(void* image, off_t offset, int whence) {
	return (off_t)image_seek(image, (fpos_t)offset, whence);
}

int main(int argc, char** argv) {
	require(argc == 2, "usage: storage-device-test WORK_DIRECTORY");
	char* root = realpath(argv[1], NULL);
	require(root != NULL, "resolve root");
	char path[1024];
	(void)snprintf(path, sizeof(path), "%s/disk.img", root);
	unsigned char pattern[IMAGE_BYTES];
	for (size_t index = 0; index < sizeof(pattern); index++) {
		pattern[index] = (unsigned char)(index * 7 + 3);
	}
	FILE* seed = fopen(path, "wb");
	require(seed != NULL &&
				fwrite(pattern, 1, sizeof(pattern), seed) == sizeof(pattern) &&
				fclose(seed) == 0,
			"seed Disk image");
	require(storage_init(root) == 0, "initialize root");
	FILE* guest = storage_fopen(path, "r+b");
	require(guest != NULL, "Guest opens its Disk image read-write");
	errno = 0;
	require(storage_open_existing(path, O_RDWR) < 0 && errno == EBUSY,
			"second writer was not refused");
	const int reader = storage_open_existing(path, O_RDONLY);
	require(reader >= 0, "reader of the attached image was refused");
	struct stat details;
	require(storage_fstat(reader, &details) == 0 && S_ISREG(details.st_mode) &&
				details.st_size == IMAGE_BYTES,
			"fstat of a reader that shares the Guest's FatFs stream");
	unsigned char bytes[512];
	require(storage_lseek(reader, 1024, SEEK_SET) == 1024 &&
				storage_read(reader, bytes, sizeof(bytes)) ==
					(ssize_t)sizeof(bytes) &&
				memcmp(bytes, pattern + 1024, sizeof(bytes)) == 0,
			"read inside the attached image");
	char other[1024];
	(void)snprintf(other, sizeof(other), "%s/other.img", root);
	require(storage_writing(path) && !storage_writing(other),
			"only the image the Guest writes counts as written");
	require(storage_close(reader) == 0 && storage_fclose(guest) == 0,
			"close handles");
	require(!storage_writing(path), "closed image still counts as written");
	free(root);
	(void)puts(
		"PASS storage device: a reader shares the Guest's FatFs image stream, "
		"only that image counts as written.");
	return 0;
}
