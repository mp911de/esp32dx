#include "marks.h"

#include "i386.h"
#include "trace.h"

enum { MARK_PORT = 0x8910 };

static CPU_CB* callbacks;
static void (*write_port)(void* io, int port, u8 value);

CPUI386* machine_cpu_new(int generation, char* memory, long size,
						 CPU_CB** ports) {
	CPUI386* cpu = cpui386_new(generation, memory, size, ports);
	callbacks = *ports;
	return cpu;
}

static void write_mark(void* io, int port, u8 value) {
	if (port == MARK_PORT) {
		trace_send(TRACE_MARK, value);
		return;
	}
	write_port(io, port, value);
}

void marks_attach(void) {
	write_port = callbacks->io_write8;
	callbacks->io_write8 = write_mark;
}
