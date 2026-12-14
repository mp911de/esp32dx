#include <stdio.h>

#include "exchange-disc.h"

int main(int argc, char** argv) {
	if (argc != 3) {
		(void)fputs("Usage: exchange-iso FOLDER ISO\n", stderr);
		return 2;
	}
	char error[512];
	if (exchange_iso_build(argv[1], argv[2], error, sizeof error) != 0) {
		(void)fprintf(stderr, "%s\n", error);
		return 1;
	}
	return 0;
}
