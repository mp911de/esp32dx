#ifndef ESP386DX_NATIVE_AUDIO_H
#define ESP386DX_NATIVE_AUDIO_H

#include <stdio.h>

#include "pc.h"

typedef struct {
	FILE* wave;
	FILE* trace;
	uint64_t frames;
	unsigned int block;
	int failed;
} Audio;

int audio_open(Audio* audio, PC* pc, const char* path, const char* trace,
			   unsigned int block);
int audio_step(Audio* audio, PC* pc, uint64_t elapsed, int finish);
int audio_close(Audio* audio);
void audio_trace_set(FILE* trace, PC* pc);
void audio_trace_mix(uint64_t frame, unsigned int count);

#endif
