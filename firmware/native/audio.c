#include "audio.h"

#include <string.h>

static void little(unsigned char* bytes, uint32_t value, unsigned int count) {
	for (unsigned int i = 0; i < count; i++) {
		bytes[i] = (unsigned char)(value >> (i * 8));
	}
}

static int header(Audio* audio) {
	unsigned char data[44] = {0};
	memcpy(data, "RIFF", 4);
	little(data + 4, (uint32_t)audio->frames * 4 + 36, 4);
	memcpy(data + 8, "WAVEfmt ", 8);
	little(data + 16, 16, 4);
	little(data + 20, 1, 2);
	little(data + 22, 2, 2);
	little(data + 24, 44100, 4);
	little(data + 28, 44100 * 4, 4);
	little(data + 32, 4, 2);
	little(data + 34, 16, 2);
	memcpy(data + 36, "data", 4);
	little(data + 40, (uint32_t)audio->frames * 4, 4);
	return fseek(audio->wave, 0, SEEK_SET) != 0 ||
		   fwrite(data, 1, sizeof(data), audio->wave) != sizeof(data);
}

int audio_open(Audio* audio, PC* pc, const char* path, const char* trace) {
	*audio = (Audio){0};
	if (!path) {
		audio_trace_set(NULL, pc);
		return 0;
	}
	audio->wave = fopen(path, "wb");
	if (!audio->wave) {
		perror(path);
		return 2;
	}
	if (header(audio)) {
		fclose(audio->wave);
		return 2;
	}
	if (trace) {
		audio->trace = fopen(trace, "w");
		if (!audio->trace) {
			perror(trace);
			fclose(audio->wave);
			return 2;
		}
		fputs(
			"kind,time_us,start_frame,frames,port,value,active,divisor,mode,reg,args,channel,address,count,command_mode,time_ns,clock,hz\n",
			audio->trace);
	}
	audio_trace_set(audio->trace, pc);
	return 0;
}

static int pull(Audio* audio, Machine* machine, unsigned int count) {
	int16_t samples[MACHINE_SOUND_FRAMES * 2];
	unsigned char bytes[MACHINE_SOUND_FRAMES * 4];
	audio_trace_mix(audio->frames, count);
	machine_sound(machine, samples, count);
	audio->frames += count;
	if (!audio->wave) {
		return 0;
	}
	for (unsigned int i = 0; i < count * 2; i++) {
		little(bytes + i * 2, (uint16_t)samples[i], 2);
	}
	if (fwrite(bytes, 4, count, audio->wave) != count) {
		audio->failed = 1;
		return 2;
	}
	return 0;
}

int audio_step(Audio* audio, Machine* machine, uint64_t elapsed) {
	while (machine_claim_audio_block(&audio->produced, elapsed)) {
		if (pull(audio, machine, MACHINE_SOUND_FRAMES)) {
			return 2;
		}
	}
	return 0;
}

int audio_finish(Audio* audio, Machine* machine, uint64_t elapsed) {
	if (audio_step(audio, machine, elapsed)) {
		return 2;
	}
	const uint64_t target = elapsed * MACHINE_SOUND_RATE / 1000000;
	if (target <= audio->produced) {
		return 0;
	}
	const unsigned int count = (unsigned int)(target - audio->produced);
	audio->produced = target;
	return pull(audio, machine, count);
}

int audio_close(Audio* audio) {
	audio->failed |= audio_trace_unsupported() != audio->unsupported;
	audio_trace_set(NULL, NULL);
	if (!audio->wave) {
		return audio->failed ? 2 : 0;
	}
	int failed = audio->failed || header(audio);
	failed |= fclose(audio->wave) != 0;
	if (audio->trace) {
		failed |= ferror(audio->trace) != 0;
		failed |= fclose(audio->trace) != 0;
	}
	return failed ? 2 : 0;
}
