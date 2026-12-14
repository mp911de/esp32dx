#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"

typedef struct {
	FILE* text;
	int post;
} Monitor;

typedef struct {
	CPUI386* cpu;
	int steps;
} Slice;

static void run(void* argument) {
	Slice* slice = argument;
	cpui386_step(slice->cpu, slice->steps);
}

static u8 read8(void* opaque, int port) {
	(void)opaque;
	(void)port;
	return 0xff;
}

static u16 read16(void* opaque, int port) { return read8(opaque, port); }

static u32 read32(void* opaque, int port) { return read8(opaque, port); }

static void write8(void* opaque, int port, u8 value) {
	Monitor* monitor = opaque;
	if (port == 0x190) {
		monitor->post = value;
		printf("POST 0x%02X\n", value);
		fflush(stdout);
	} else if (port == 0xe9) {
		if (fputc(value, monitor->text) == EOF) {
			perror("CPU text output");
			exit(2);
		}
	}
}

static void write16(void* opaque, int port, u16 value) {
	write8(opaque, port, (u8)value);
}

static void write32(void* opaque, int port, u32 value) {
	write8(opaque, port, (u8)value);
}

int main(int argc, char** argv) {
	if (argc != 3 && argc != 4) {
		fprintf(stderr, "Usage: %s BIOS TEXT_OUTPUT [TRACE_POST]\n", argv[0]);
		return 2;
	}
	Monitor monitor = {.text = fopen(argv[2], "wb"), .post = -1};
	if (monitor.text == NULL) {
		perror(argv[2]);
		return 2;
	}
	if (setvbuf(monitor.text, NULL, _IOLBF, 0) != 0) {
		perror("CPU text buffering");
		return 2;
	}
	const int memory_size = 16 * 1024 * 1024;
	char* memory = bigmalloc(memory_size);
	load_rom(memory, argv[1], 0x100000, 1);
	CPU_CB* callbacks = NULL;
	CPUI386* cpu = cpui386_new(3, memory, memory_size, &callbacks);
	callbacks->io = &monitor;
	callbacks->io_read8 = read8;
	callbacks->io_read16 = read16;
	callbacks->io_read32 = read32;
	callbacks->io_write8 = write8;
	callbacks->io_write16 = write16;
	callbacks->io_write32 = write32;
	int halted = 0;
	int stopped = 0;
	int trace_post = argc == 4 ? (int)strtol(argv[3], NULL, 0) : -1;
	CPUI386_State history[32];
	unsigned int recorded = 0;
	const long* cycles = cpui386_cycle_counter(cpu);
	while (*cycles < 600000000) {
		long previous = *cycles;
		int steps = trace_post >= 0 ? 1 : 10240;
		if (trace_post >= 0 && monitor.post == trace_post) {
			cpui386_get_state(cpu, &history[recorded++ % 32]);
			if (recorded >= 4) {
				CPUI386_State* current = &history[(recorded - 1) % 32];
				CPUI386_State* prior = &history[(recorded - 2) % 32];
				if (current->ip == prior->ip &&
					current->flags == prior->flags &&
					memcmp(current->gpr, prior->gpr, sizeof(current->gpr)) ==
						0) {
					break;
				}
			}
		}
		Slice slice = {cpu, steps};
		if (machine_guard(run, &slice)) {
			stopped = 1;
			break;
		}
		if (*cycles == previous) {
			halted = 1;
			break;
		}
	}
	for (unsigned int index = recorded > 32 ? recorded - 32 : 0;
		 index < recorded; index++) {
		CPUI386_State* snapshot = &history[index % 32];
		printf("TRACE cs=%04X ip=%08X ax=%08X dx=%08X sp=%08X flags=%08X\n",
			   snapshot->seg[1], snapshot->ip, snapshot->gpr[0],
			   snapshot->gpr[2], snapshot->gpr[4], snapshot->flags);
	}
	CPUI386_State state;
	cpui386_get_state(cpu, &state);
	if (stopped) {
		printf("STOP CPU core abort cs=0x%04X ip=0x%08X\n", state.seg[1],
			   state.ip);
	}
	printf(
		"FINAL post=0x%02X halted=%d cs=0x%04X ip=0x%08X exception=%d "
		"guest_us=%llu\n",
		monitor.post, halted, state.seg[1], state.ip, cpui386_get_excno(cpu),
		(unsigned long long)*cycles / 10);
	if (fclose(monitor.text) != 0) {
		perror(argv[2]);
		return 2;
	}
	cpui386_delete(cpu);
	free(memory);
	return stopped ? 3 : halted ? 0 : 1;
}
