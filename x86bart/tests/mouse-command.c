#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { DISK = 67092480, SECTOR = 512 };

static const unsigned char show_mouse_bytes[] = {
	0xfa, 0x31, 0xdb, 0x8e, 0xd3, 0xbc, 0x00, 0x7c, 0x0e, 0x1f, 0xb8, 0x00, 0xb8, 0x8e, 0xc0, 0x31, 0xff,
	0xb0, 0xa8, 0xe6, 0x64, 0xb0, 0xd4, 0xe6, 0x64, 0xb0, 0xf4, 0xe6, 0x60, 0xe4, 0x64, 0xa8, 0x01, 0x74,
	0xfa, 0xe4, 0x60, 0xd4, 0x10, 0x50, 0x88, 0xe0, 0xe8, 0x0a, 0x00, 0x58, 0xe8, 0x06, 0x00, 0xb8, 0x20,
	0x07, 0xab, 0xeb, 0xe6, 0x3c, 0x0a, 0x72, 0x02, 0x04, 0x07, 0x04, 0x30, 0xb4, 0x07, 0xab, 0xc3,
};

static const char script[] =
	"until 10000 FA\n"
	"mouse 5,3,1\n"
	"until 1000 FA 29 05 FD \n"
	"mouse 0,0,0\n"
	"until 1000 FA 29 05 FD 08 00 00 \n"
	"mouse -300,0,0\n"
	"until 1000 08 00 00 18 81 00 18 81 00 18 D2 00 \n";

static void need(int good, const char* what) {
	if (!good) {
		perror(what);
		exit(EXIT_FAILURE);
	}
}

static void put(const char* name, const void* data, size_t size, long whole) {
	FILE* file = fopen(name, "wb");
	need(file != NULL && fwrite(data, 1, size, file) == size && fflush(file) == 0 && ftruncate(fileno(file), whole) == 0 && fclose(file) == 0, name);
}

int main(int argc, char** argv) {
	if (argc != 4) {
		fprintf(stderr, "%s EMULATOR BIOS VGABIOS\n", argv[0]);
		return EXIT_FAILURE;
	}
	char folder[] = "/tmp/mouse-command-XXXXXX";
	need(mkdtemp(folder) != NULL && chdir(folder) == 0, folder);
	unsigned char sector[SECTOR] = {0};
	memcpy(sector, show_mouse_bytes, sizeof(show_mouse_bytes));
	sector[510] = 0x55;
	sector[511] = 0xaa;
	put("disk", sector, sizeof(sector), DISK);
	put("script", script, sizeof(script) - 1, sizeof(script) - 1);
	const pid_t child = fork();
	need(child >= 0, "fork");
	if (child == 0) {
		execl(argv[1], argv[1], "interpret", argv[2], argv[3], "disk", "script", NULL);
		_exit(127);
	}
	int status;
	need(waitpid(child, &status, 0) == child, "waitpid");
	need(unlink("disk") == 0 && unlink("script") == 0 && rmdir(folder) == 0, folder);
	const int moved = WIFEXITED(status) && WEXITSTATUS(status) == 0;
	puts(moved ? "mouse-command: the Guest reads the moves and the button" : "mouse-command: the Guest did not read the moves and the button");
	return moved ? EXIT_SUCCESS : EXIT_FAILURE;
}
