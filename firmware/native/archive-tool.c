#include <stdio.h>
#include <string.h>

#include "archive.h"

int main(int argc, char** argv) {
	char error[512];
	int result = 0;
	if (argc == 4 && strcmp(argv[1], "zip") == 0) {
		result = archive_zip(argv[2], argv[3], error, sizeof error);
	} else if (argc == 4 && strcmp(argv[1], "unzip") == 0) {
		result = archive_unzip(argv[2], argv[3], error, sizeof error);
	} else {
		(void)fputs("Usage: archive-tool zip FOLDER_OR_FILE ZIP | archive-tool unzip ZIP FOLDER\n", stderr);
		return 2;
	}
	if (result != 0) {
		(void)fprintf(stderr, "%s\n", error);
		return 1;
	}
	return 0;
}
