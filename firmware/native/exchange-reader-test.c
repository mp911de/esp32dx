#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "exchange-disc.h"
#include "storage.h"

enum { SECTOR = 2048, BATCH = 7 };

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL folder disc: %s\n", message);
		exit(1);
	}
}

static void compare(ExchangeDisc* disc, FILE* iso, uint32_t first,
					uint32_t count) {
	uint8_t expected[BATCH * SECTOR];
	uint8_t actual[BATCH * SECTOR];
	require(count <= BATCH, "test batch bound");
	require(fseeko(iso, (off_t)first * SECTOR, SEEK_SET) == 0,
			"position oracle");
	require(fread(expected, SECTOR, count, iso) == count, "read oracle");
	memset(actual, 0xa5, sizeof actual);
	require(exchange_disc_read(disc, first, actual, count) == 0,
			"read folder sectors");
	if (memcmp(actual, expected, (size_t)count * SECTOR) != 0) {
		(void)fprintf(stderr, "FAIL folder disc: sector %u, count %u differs\n",
					  first, count);
		exit(1);
	}
}

static void changed_source(const char* beside) {
	const size_t length = strlen(beside) + 32;
	char* folder = malloc(length);
	char* path = malloc(length + 16);
	require(folder != NULL && path != NULL, "allocate short source paths");
	(void)snprintf(folder, length, "%s.short-XXXXXX", beside);
	require(mkdtemp(folder) != NULL, "create short source folder");
	(void)snprintf(path, length + 16, "%s/PAYLOAD.BIN", folder);
	const int file = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
	require(file >= 0, "create short source");
	uint8_t data[SECTOR];
	memset(data, 0x5a, sizeof data);
	for (int i = 0; i < 3; i++) {
		require(write(file, data, sizeof data) == sizeof data,
				"write source beyond one sector");
	}
	char error[512];
	ExchangeDisc* disc = exchange_disc_open(folder, error, sizeof error);
	require(disc != NULL, "open short source disc");
	const uint32_t first = exchange_disc_sectors(disc) - 150 - 3;
	require(exchange_disc_read(disc, first, data, 1) == 0 && data[0] == 0x5a,
			"source data before external truncation");
	require(ftruncate(file, 0) == 0, "truncate source outside storage API");
	require(exchange_disc_read(disc, first, data, 1) == -1 && errno == EIO,
			"short source is an I/O failure");
	require(close(file) == 0 && unlink(path) == 0,
			"remove source outside storage API");
	require(exchange_disc_read(disc, first, data, 1) == -1 && errno == ENOENT,
			"missing source is an I/O failure");
	exchange_disc_close(disc);
	require(rmdir(folder) == 0, "remove short source folder");
	free(path);
	free(folder);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		(void)fputs("Usage: exchange-reader-test FOLDER ISO\n", stderr);
		return 2;
	}
	char error[512];
	ExchangeDisc* disc = exchange_disc_open(argv[1], error, sizeof error);
	if (disc == NULL) {
		(void)fprintf(stderr, "FAIL folder disc: %s\n", error);
		return 1;
	}
	FILE* iso = fopen(argv[2], "rb");
	require(iso != NULL, "open oracle");
	require(fseeko(iso, 0, SEEK_END) == 0, "measure oracle");
	const off_t size = ftello(iso);
	const uint32_t sectors = exchange_disc_sectors(disc);
	require(size >= 0 && (uint64_t)size == (uint64_t)sectors * SECTOR,
			"folder disc and oracle sector count");
	for (uint32_t sector = sectors; sector > 0; sector--) {
		compare(disc, iso, sector - 1, 1);
	}
	for (uint32_t sector = 0; sector < sectors;) {
		const uint32_t count =
			sectors - sector < BATCH ? sectors - sector : BATCH;
		compare(disc, iso, sector, count);
		sector += count;
	}
	uint32_t random = 1;
	for (uint32_t i = 0; i < sectors; i++) {
		random = random * 1664525U + 1013904223U;
		compare(disc, iso, random % sectors, 1);
	}
	uint8_t data[SECTOR];
	require(exchange_disc_read(disc, sectors, data, 1) == -1 && errno == EINVAL,
			"past end refused");
	require(
		exchange_disc_read(disc, UINT32_MAX, data, 2) == -1 && errno == EINVAL,
		"wrapped range refused");
	require(
		exchange_disc_read(disc, 0, data, UINT32_MAX) == -1 && errno == EINVAL,
		"oversized range refused");
	require(exchange_disc_read(disc, 0, NULL, 1) == -1 && errno == EINVAL,
			"null destination refused");
	require(exchange_disc_read(NULL, 0, data, 1) == -1 && errno == EINVAL,
			"null disc refused");
	require(exchange_disc_read(disc, sectors, NULL, 0) == 0,
			"empty range at end accepted");
	require(fclose(iso) == 0, "close oracle");
	exchange_disc_close(disc);
	changed_source(argv[2]);
	(void)printf(
		"ok   folder disc %u sectors equal oracle in reverse, batches, and "
		"random reads\n",
		sectors);
	return 0;
}
