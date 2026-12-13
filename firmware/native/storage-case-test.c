#define STORAGE_IO_IMPLEMENTATION
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "storage-io.h"

static char lower[1024];
static char upper[1024];
static char alias[1024];
static char lower_data[1024];
static char upper_data[1024];

FILE* storage_test_fopen(const char* path, const char* mode);
char* storage_test_realpath(const char* path, char* resolved);
int storage_test_stat(const char* path, struct stat* details);

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL storage identity: %s\n", message);
		exit(1);
	}
}

static const char* backing(const char* path) {
	if (strcmp(path, lower) == 0 || strcmp(path, alias) == 0) {
		return lower_data;
	}
	if (strcmp(path, upper) == 0) {
		return upper_data;
	}
	return path;
}

FILE* storage_test_fopen(const char* path, const char* mode) {
	return fopen(backing(path), mode);
}

char* storage_test_realpath(const char* path, char* resolved) {
	if (backing(path) != path) {
		if (resolved != NULL) {
			(void)strcpy(resolved, path);
			return resolved;
		}
		return strdup(path);
	}
	return realpath(path, resolved);
}

int storage_test_stat(const char* path, struct stat* details) {
	return stat(backing(path), details);
}

static void seed(const char* path, const char* text) {
	FILE* file = fopen(path, "wb");
	require(file != NULL && fwrite(text, 1, 4, file) == 4 && fclose(file) == 0,
			"seed case-sensitive filesystem fixture");
}

int main(int argc, char** argv) {
	require(argc == 2, "usage: storage-case-test WORK_DIRECTORY");
	char* root = realpath(argv[1], NULL);
	require(root != NULL, "resolve root");
	(void)snprintf(lower, sizeof(lower), "%s/case.img", root);
	(void)snprintf(upper, sizeof(upper), "%s/CASE.IMG", root);
	(void)snprintf(alias, sizeof(alias), "%s/same-inode.img", root);
	(void)snprintf(lower_data, sizeof(lower_data), "%s/lower-data", root);
	(void)snprintf(upper_data, sizeof(upper_data), "%s/upper-data", root);
	seed(lower_data, "AAAA");
	seed(upper_data, "BBBB");
	struct stat first;
	struct stat second;
	require(stat(lower_data, &first) == 0 && stat(upper_data, &second) == 0 &&
				first.st_ino != second.st_ino,
			"case fixtures must be different files");
	require(storage_init(root) == 0, "initialize root");
	FILE* writer = storage_fopen(lower, "r+b");
	require(writer != NULL && storage_fseek(writer, 2, SEEK_SET) == 0,
			"open lower-case writer");
	FILE* different = storage_fopen(upper, "rb");
	require(different != NULL, "distinct upper-case file was blocked");
	char text[4];
	require(storage_fread(text, 1, sizeof(text), different) == sizeof(text) &&
				memcmp(text, "BBBB", 4) == 0,
			"distinct case-sensitive path returned another image's bytes");
	require(storage_fclose(different) == 0, "close upper-case reader");
	different = storage_fopen(upper, "r+b");
	require(different != NULL && storage_fclose(different) == 0,
			"distinct upper-case image cannot be edited");
	FILE* same = storage_fopen(alias, "rb");
	require(same != NULL &&
				storage_fread(text, 1, sizeof(text), same) == sizeof(text) &&
				memcmp(text, "AAAA", 4) == 0 && storage_ftell(writer) == 2,
			"same-inode alias failed to share backend independently");
	errno = 0;
	require(storage_unlink(alias) == -1 && errno == EBUSY,
			"same-inode alias bypassed active-image mutation lock");
	require(storage_fclose(writer) == 0 &&
				storage_fseek(same, 0, SEEK_SET) == 0 &&
				storage_fread(text, 1, sizeof(text), same) == sizeof(text) &&
				memcmp(text, "AAAA", 4) == 0 && storage_fclose(same) == 0,
			"same-inode alias lost backend when writer closed");
	free(root);
	(void)puts(
		"PASS storage identity: distinct case-sensitive paths stay separate, "
		"same-inode aliases share safely.");
	return 0;
}
