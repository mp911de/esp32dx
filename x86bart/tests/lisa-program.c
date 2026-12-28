#include "clets-test.h"

static void expect_files(size_t count, const char* const names[]) {
	DIR* folder = opendir(".");
	if (!folder) {
		fail("cannot list the work folder");
	}
	size_t found = 0;
	for (struct dirent* file; (file = readdir(folder));) {
		if (file->d_name[0] == '.') {
			continue;
		}
		size_t i = 0;
		while (i < count && strcmp(file->d_name, names[i])) {
			i++;
		}
		if (i == count) {
			fail("%s: not expected", file->d_name);
		}
		found++;
	}
	closedir(folder);
	if (found != count) {
		fail("%zu files, expected %zu", found, count);
	}
}

int main(int argc, char** argv) {
	if (argc != 4) {
		fail("Usage: lisa-program LISA INPUT EXPECTED");
	}
	uint8_t input[4096];
	char expected[4096], report[4096];
	size_t size = read_bytes(argv[2], input, sizeof input);
	expected[read_bytes(argv[3], (uint8_t*)expected, sizeof expected - 1)] = 0;
	enter_work();
	add_bytes("program.ir", input, size);
	run(0, (char*[]){argv[1], "--tier", "flags", "program.ir", NULL});
	expect_text("stdout", "");
	expect_text("stderr", "");
	expect_files(
		5, (const char*[]){"program.ir", "program.flags.ir",
						   "program.flags.report.txt", "stdout", "stderr"});
	expect_text("program.flags.ir", expected);
	report[read_bytes("program.flags.report.txt", (uint8_t*)report,
					  sizeof report - 1)] = 0;
	if (!strstr(report, "\npass qemu-signed-less-branch matches 1 ops 8 7\n")) {
		fail("program.flags.report.txt holds:\n%s", report);
	}
}
