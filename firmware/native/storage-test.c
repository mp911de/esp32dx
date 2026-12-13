#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "archive.h"
#include "storage-io.h"

enum { BLOCK = 512, SOURCE_BLOCKS = 512, FILE_MODE = 0600 };

static atomic_bool attempted;
static atomic_bool entered;
static atomic_bool running;
static atomic_bool reader_ready;
static atomic_uint progress;
static atomic_int failed;
static char source[1024];
static char destination[1024];
static char image[1024];

static void require(bool condition, const char* message) {
	if (!condition) {
		(void)fprintf(stderr, "FAIL storage: %s\n", message);
		exit(1);
	}
}

static void* contender(void* unused) {
	(void)unused;
	atomic_store(&attempted, true);
	storage_lock();
	atomic_store(&entered, true);
	storage_unlock();
	return NULL;
}

static void mutex_test(void) {
	pthread_t thread;
	storage_lock();
	require(pthread_create(&thread, NULL, contender, NULL) == 0,
			"start mutex contender");
	while (!atomic_load(&attempted)) {
		const struct timespec delay = {.tv_nsec = 1000000};
		(void)nanosleep(&delay, NULL);
	}
	const struct timespec delay = {.tv_nsec = 20000000};
	(void)nanosleep(&delay, NULL);
	const bool excluded = !atomic_load(&entered);
	storage_unlock();
	(void)pthread_join(thread, NULL);
	require(excluded, "another task entered while storage mutex was held");
	require(atomic_load(&entered), "mutex contender never resumed");
}

static void* guest_io(void* unused) {
	(void)unused;
	FILE* disk = fopen(image, "r+b");
	if (disk == NULL) {
		atomic_store(&failed, 1);
		atomic_store(&reader_ready, true);
		return NULL;
	}
	atomic_store(&reader_ready, true);
	unsigned char block[BLOCK];
	unsigned char readback[BLOCK];
	unsigned sequence = 0;
	while (atomic_load(&running)) {
		memset(block, (int)(sequence & 0xffU), sizeof(block));
		if (fseek(disk, 0, SEEK_SET) != 0 ||
			fwrite(block, 1, sizeof(block), disk) != sizeof(block) ||
			fseek(disk, 0, SEEK_SET) != 0 ||
			fread(readback, 1, sizeof(readback), disk) != sizeof(readback) ||
			memcmp(block, readback, sizeof(block)) != 0) {
			atomic_store(&failed, 1);
			break;
		}
		atomic_fetch_add(&progress, 1);
		sequence++;
	}
	(void)fclose(disk);
	return NULL;
}

static void shared_reader_test(void) {
	FILE* writer = fopen(image, "w+b");
	require(writer != NULL, "open writer for shared readers");
	unsigned char block[BLOCK];
	for (size_t byte = 0; byte < sizeof(block); byte++) {
		block[byte] = (unsigned char)byte;
	}
	require(fwrite(block, 1, sizeof(block), writer) == sizeof(block),
			"seed shared image");
	require(fseek(writer, 100, SEEK_SET) == 0, "position image writer");
	FILE* first = fopen(image, "rb");
	FILE* second = fopen(image, "rb");
	const int descriptor = open(image, O_RDONLY);
	require(first != NULL && second != NULL && descriptor >= 0,
			"read-only view of active image unavailable");
	unsigned char bytes[16];
	require(
		fread(bytes, 1, sizeof(bytes), first) == sizeof(bytes) && bytes[0] == 0,
		"first reader has wrong data");
	require(fseek(second, 64, SEEK_SET) == 0 &&
				fread(bytes, 1, sizeof(bytes), second) == sizeof(bytes) &&
				bytes[0] == 64,
			"second reader has no independent offset");
	require(lseek(descriptor, 32, SEEK_SET) == 32 &&
				read(descriptor, bytes, sizeof(bytes)) == sizeof(bytes) &&
				bytes[0] == 32,
			"descriptor reader has no independent offset");
	struct stat details;
	require(fstat(descriptor, &details) == 0 && details.st_size == BLOCK,
			"descriptor facade has wrong file metadata");
	require(ftell(writer) == 100 && ftell(first) == 16 && ftell(second) == 80,
			"reader changed another file position");
	require(fgetc(second) == 80 && ftell(second) == 81 && ftell(writer) == 100,
			"libc cookie read changed writer position");
	const unsigned char replacement = 0xe7;
	require(fwrite(&replacement, 1, 1, writer) == 1,
			"write with readers attached");
	require(fseek(second, 100, SEEK_SET) == 0 &&
				fread(bytes, 1, 1, second) == 1 && bytes[0] == replacement,
			"reader did not see flushed Guest data");
	errno = 0;
	require(write(descriptor, bytes, 1) == -1 && errno == EBADF,
			"read-only facade accepted a write");
	require(fclose(writer) == 0, "close writer before readers");
	require(fread(bytes, 1, sizeof(bytes), first) == sizeof(bytes) &&
				bytes[0] == 16,
			"reader lost backend when writer closed");
	errno = 0;
	require(unlink(image) == -1 && errno == EBUSY,
			"reader allowed image deletion");
	require(fclose(first) == 0 && fclose(second) == 0, "close FILE readers");
	require(read(descriptor, bytes, sizeof(bytes)) == sizeof(bytes) &&
				bytes[0] == 48,
			"descriptor lost backend after FILE readers closed");
	require(close(descriptor) == 0, "close final descriptor reader");
	const int raw_writer = open(image, O_RDWR);
	require(raw_writer >= 0, "final reader kept backend lease alive");
	FILE* raw_reader = fopen(image, "rb");
	require(raw_reader != NULL && fseek(raw_reader, 100, SEEK_SET) == 0 &&
				fread(bytes, 1, 1, raw_reader) == 1 && bytes[0] == replacement,
			"read-only facade cannot share descriptor writer");
	require(close(raw_writer) == 0 && fseek(raw_reader, 0, SEEK_SET) == 0 &&
				fread(bytes, 1, 1, raw_reader) == 1 && bytes[0] == 0,
			"descriptor writer close invalidated FILE reader");
	require(fclose(raw_reader) == 0, "close descriptor-backed reader");
	(void)puts(
		"PASS storage: shared FILE/descriptor readers preserve offsets, see "
		"Guest writes and retain backend through owner close.");
}

static void archive_test(void) {
	char input[1200];
	(void)snprintf(input, sizeof(input), "%s/random.bin", source);
	FILE* file = fopen(input, "wb");
	require(file != NULL, "create archive input");
	unsigned char bytes[STORAGE_IO_CHUNK];
	uint32_t random = 1;
	for (int block = 0; block < SOURCE_BLOCKS; block++) {
		for (size_t byte = 0; byte < sizeof(bytes); byte++) {
			random ^= random << 13;
			random ^= random >> 17;
			random ^= random << 5;
			bytes[byte] = (unsigned char)random;
		}
		require(fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes),
				"write archive input");
	}
	require(fclose(file) == 0, "close archive input");
	file = fopen(image, "wb");
	require(file != NULL, "create Disk image");
	require(fwrite(bytes, 1, BLOCK, file) == BLOCK, "seed Disk image");
	require(fclose(file) == 0, "close seeded Disk image");
	atomic_store(&running, true);
	pthread_t reader;
	require(pthread_create(&reader, NULL, guest_io, NULL) == 0,
			"start image I/O task");
	while (!atomic_load(&reader_ready)) {
		const struct timespec delay = {.tv_nsec = 1000000};
		(void)nanosleep(&delay, NULL);
	}
	require(!atomic_load(&failed), "open Disk image for I/O");
	errno = 0;
	require(unlink(image) != 0 && errno == EBUSY,
			"File explorer deleted an open Disk image");
	errno = 0;
	require(fopen(image, "wb") == NULL && errno == EBUSY,
			"File explorer truncated an open Disk image");
	char alias[sizeof(image)];
	(void)snprintf(alias, sizeof(alias), "%s", image);
	char* basename = strrchr(alias, '/');
	require(basename != NULL, "image path has no folder");
	memcpy(basename + 1, "GUEST.IMG", sizeof("GUEST.IMG"));
	errno = 0;
	require(fopen(alias, "wb") == NULL && errno == EBUSY,
			"case alias bypassed active-image lease");
	errno = 0;
	require(rename(image, destination) != 0 && errno == EBUSY,
			"File explorer renamed an open image");
	const unsigned before = atomic_load(&progress);
	char error[256] = "";
	const int result = archive_zip(source, destination, error, sizeof(error));
	const unsigned after = atomic_load(&progress);
	atomic_store(&running, false);
	(void)pthread_join(reader, NULL);
	if (result != 0) {
		(void)fprintf(stderr, "Archive error: %s\n", error);
	}
	require(result == 0, "archive failed");
	require(!atomic_load(&failed),
			"Disk image contents changed during archive");
	require(after > before, "archive starved image access for its whole run");
	const StorageStats stats = storage_stats();
	require(stats.largest_io <= STORAGE_IO_CHUNK,
			"storage operation exceeded chunk budget");
	(void)printf(
		"PASS storage: image I/O completed %u times during zip, largest I/O %u "
		"bytes.\n",
		after - before, stats.largest_io);
}

int main(int argc, char** argv) {
	require(argc == 2, "usage: storage-test WORK_DIRECTORY");
	require(storage_init(argv[1]) == 0, "initialize storage root");
	(void)snprintf(source, sizeof(source), "%s/source", argv[1]);
	(void)snprintf(destination, sizeof(destination), "%s/output.zip", argv[1]);
	(void)snprintf(image, sizeof(image), "%s/guest.img", argv[1]);
	require(mkdir(source, 0700) == 0, "create source folder");
	mutex_test();
	shared_reader_test();
	archive_test();
	void* checkpoint = storage_startup_checkpoint();
	FILE* abandoned = fopen(image, "r+b");
	require(abandoned != NULL, "open image during construction");
	storage_startup_rollback(checkpoint);
	FILE* recovered = fopen(image, "r+b");
	require(recovered != NULL, "constructor failure left image lease open");
	require(fclose(recovered) == 0, "close image after construction rollback");
	storage_unavailable("The SD card was removed. Reinsert it and reboot.");
	require(!storage_available(), "removed storage reported ready");
	require(fopen(image, "rb") == NULL, "removed storage accepted new access");
	require(strstr(storage_status(), "removed") != NULL,
			"removed storage has no readable status");
	(void)puts(
		"PASS storage: shared mutex, image leases and missing-card status.");
	return 0;
}
