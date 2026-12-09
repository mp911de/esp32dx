#include "audio.h"

static FILE* trace_file;
static PC* trace_pc;

void audio_trace_set(FILE* trace, PC* pc) {
	trace_file = trace;
	trace_pc = pc;
}

static void record(unsigned int port, unsigned int value) {
	if (trace_file) {
		fprintf(trace_file, "io,%u,0,0,%u,%u,%d,%d,%d\n", get_uticks(), port,
				value, pcspk_get_active_out(trace_pc->pcspk),
				pit_get_initial_count(trace_pc->pit, 2),
				pit_get_mode(trace_pc->pit, 2));
	}
}

void native_pit_write(void* pit, uint32_t port, uint32_t value) {
	i8254_ioport_write(pit, port, value);
	record(port, value);
}

void native_speaker_write(void* speaker, uint32_t value) {
	pcspk_ioport_write(speaker, value);
	record(0x61, value);
}

void audio_trace_mix(uint64_t frame, unsigned int count) {
	if (trace_file) {
		fprintf(trace_file, "mix,%u,%llu,%u,0,0,%d,%d,%d\n", get_uticks(),
				(unsigned long long)frame, count,
				pcspk_get_active_out(trace_pc->pcspk),
				pit_get_initial_count(trace_pc->pit, 2),
				pit_get_mode(trace_pc->pit, 2));
	}
}
