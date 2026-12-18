#ifndef ESP386DX_NATIVE_AUDIO_H
#define ESP386DX_NATIVE_AUDIO_H

#include <stdio.h>

#include "machine-core.h"

typedef struct {
	FILE* wave;
	FILE* trace;
	uint64_t frames;
	uint64_t produced;
	int failed;
	unsigned long unsupported;
} Audio;

int audio_open(Audio* audio, PC* pc, const char* path, const char* trace);
int audio_step(Audio* audio, Machine* machine, uint64_t elapsed);
int audio_finish(Audio* audio, Machine* machine, uint64_t elapsed);
int audio_close(Audio* audio);
void audio_trace_set(FILE* trace, PC* pc);
unsigned long audio_trace_unsupported(void);
void audio_trace_mix(uint64_t frame, unsigned int count);

#endif
