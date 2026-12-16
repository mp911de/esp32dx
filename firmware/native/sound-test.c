#include "sound.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void require(bool condition, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL sound %s\n", message);
		exit(1);
	}
}

static void conservation(const Sound* sound) {
	require(sound->counters.written == sound->counters.consumed +
			sound->counters.dropped + sound->count, "frame conservation");
	require(sound->count <= SOUND_CAPACITY, "bounded latency");
}

int main(void) {
	int16_t channels[] = {32767, 32767, -32768, -32768, 32767, -32768, 2000, 0};
	sound_mono(channels, 4);
	require(channels[0] == 32767 && channels[2] == -32768 &&
		channels[4] == 0 && channels[6] == 1000 && channels[7] == 1000,
		"headphones preserve both channels without overflow");
	require(sound_gain(SOUND_LEVELS) == 191 + (int)(SOUND_FULL_VOLUME_DB * 2) && sound_gain(0) == 0,
		"volume 16 is the full volume constant and 0 is mute");
	for (unsigned level = 2; level <= SOUND_LEVELS; level++) {
		require(sound_gain(level) - sound_gain(level - 1) == 4, "every volume step is 2dB");
	}
	int16_t hush[8] = {0};
	require(sound_silent(hush, 4), "zeros are silence");
	hush[7] = -1;
	require(!sound_silent(hush, 4), "one sample is not silence");
	Sound sound = {0};
	int16_t input[SOUND_BLOCK * 2];
	int16_t output[SOUND_BLOCK * 2];
	Sound delay = {0};
	enum { PRIME = SOUND_TARGET / SOUND_BLOCK, AGE = SOUND_TARGET - SOUND_BLOCK };
	for (unsigned tick = 0; tick < 2 * PRIME; tick++) {
		for (unsigned i = 0; i < SOUND_BLOCK; i++) {
			input[i * 2] = (int16_t)(1000 + tick * SOUND_BLOCK + i);
			input[i * 2 + 1] = input[i * 2];
		}
		sound_write(&delay, input, SOUND_BLOCK);
		sound_read(&delay, output, SOUND_BLOCK);
		if (tick >= PRIME) {
			for (unsigned i = 0; i < SOUND_BLOCK; i++) {
				require(output[i * 2] == (int16_t)(1000 + tick * SOUND_BLOCK + i - AGE),
					"FIFO output age is the target less one block after prime");
			}
		}
		conservation(&delay);
	}
	uint64_t generated = 0;
	double due = 0;
	int16_t previous = 0;
	unsigned audible = 0;
	for (unsigned tick = 0; tick < 60000; tick++) {
		const double ppm = 2500 * sin((double)tick / 12000);
		due += SOUND_BLOCK * (1 + ppm / 1000000);
		while (due >= SOUND_BLOCK) {
			for (unsigned i = 0; i < SOUND_BLOCK; i++) {
				const int16_t sample = (int16_t)(12000 *
					sin((double)generated++ * 2 * 3.141592653589793 * 440 / SOUND_RATE));
				input[i * 2] = sample;
				input[i * 2 + 1] = (int16_t)-sample;
			}
			sound_write(&sound, input, SOUND_BLOCK);
			due -= SOUND_BLOCK;
		}
		sound_read(&sound, output, SOUND_BLOCK);
		for (unsigned i = 0; i < SOUND_BLOCK; i++) {
			require(abs(output[i * 2] - previous) < 1100, "continuous drift output");
			require(abs(output[i * 2] + output[i * 2 + 1]) <= 1, "stereo continuity");
			audible += output[i * 2] != 0;
			previous = output[i * 2];
		}
		conservation(&sound);
		if (tick > 100) {
			require(sound.count < SOUND_TARGET + 344, "drift delay below 66 ms");
		}
	}
	require(audible > 7000000, "audible drift output");
	require(sound.counters.overruns == 0 && sound.counters.underruns == 0,
			"wandering clocks need no drop or restart");
	printf("clock 174.15s wandering +/-2500ppm peak=%zu frames, drops=%llu underruns=%llu\n",
		   sound.counters.peak, (unsigned long long)sound.counters.dropped,
		   (unsigned long long)sound.counters.underruns);
	for (unsigned block = 0; block < 2 * SOUND_CAPACITY / SOUND_BLOCK; block++) {
		sound_read(&sound, output, SOUND_BLOCK);
		for (unsigned i = 0; i < SOUND_BLOCK; i++) {
			require(abs(output[i * 2] - previous) < 1100, "underrun fade continuity");
			previous = output[i * 2];
		}
	}
	require(sound.counters.underruns == 1 && sound.counters.silence > 0,
			"one underrun per stall");
	require(sound.count == 0, "stopped Guest cannot retain stale interpolation tail");
	for (unsigned i = 0; i < SOUND_BLOCK * 2; i++) {
		require(output[i] == 0, "stopped Guest produces exact silence");
	}
	for (unsigned block = 0; block < 2 * SOUND_CAPACITY / SOUND_BLOCK; block++) {
		sound_write(&sound, input, SOUND_BLOCK);
		conservation(&sound);
	}
	require(sound.counters.overruns > 0 && sound.counters.dropped > 0,
			"burst drops oldest frames");
	sound_read(&sound, output, SOUND_BLOCK);
	require(sound.playing, "reprime after a burst");
	conservation(&sound);
	Sound exact = {0};
	int16_t burst[SOUND_CAPACITY * 4];
	memset(burst, 0, sizeof(burst));
	sound_write(&exact, burst, SOUND_CAPACITY * 2);
	require(exact.count == SOUND_TARGET &&
			exact.counters.dropped == SOUND_CAPACITY * 2 - SOUND_TARGET &&
			exact.counters.overruns == 1, "oversize burst counters");
	conservation(&exact);
	Sound tail = {.count = 1, .playing = true, .fraction = 327};
	tail.frames[1][0] = 30000;
	sound_read(&tail, output, 2);
	require(output[0] == 0 && output[2] == 0 &&
			tail.counters.underruns == 1, "tail cannot interpolate unbuffered data");
	Sound jump = {.count = SOUND_CAPACITY, .playing = true,
		.last = {16000, 16000}, .counters.written = SOUND_CAPACITY};
	for (unsigned i = 0; i < SOUND_CAPACITY * 4; i++) {
		burst[i] = -16000;
	}
	sound_write(&jump, burst, SOUND_CAPACITY * 2);
	sound_read(&jump, output, SOUND_BLOCK);
	previous = 16000;
	for (unsigned i = 0; i < SOUND_BLOCK; i++) {
		require(abs(output[i * 2] - previous) <= 1000, "overflow crossfade continuity");
		previous = output[i * 2];
	}
	conservation(&jump);
	Sound drawing = {0};
	uint64_t made = 0;
	for (uint64_t frame = 0; frame < 60 * SOUND_RATE; frame += SOUND_BLOCK) {
		const uint64_t in_picture = frame % (SOUND_RATE * 645 / 10000);
		while (in_picture >= SOUND_RATE * 45 / 1000 && made + SOUND_BLOCK <= frame) {
			sound_write(&drawing, input, SOUND_BLOCK);
			made += SOUND_BLOCK;
		}
		sound_read(&drawing, output, SOUND_BLOCK);
		conservation(&drawing);
	}
	printf("drawing 45ms of every 64.5ms: underruns=%llu overruns=%llu\n",
		(unsigned long long)drawing.counters.underruns, (unsigned long long)drawing.counters.overruns);
	require(drawing.counters.underruns == 0 && drawing.counters.overruns == 0,
		"plays on while the Guest draws a picture for 45ms");
	SoundVoice voices[SOUND_VOICES] = {0};
	int16_t clip[SOUND_BLOCK + 10];
	for (unsigned i = 0; i < SOUND_BLOCK + 10; i++) {
		clip[i] = (int16_t)((i + 1) * 100);
	}
	sound_play(voices, (const uint8_t*)clip, sizeof(clip));
	memset(output, 0, sizeof(output));
	sound_mix(voices, output, SOUND_BLOCK);
	for (unsigned i = 0; i < SOUND_BLOCK; i++) {
		require(output[i * 2] == (int)(i + 1) * SOUND_FEEDBACK_PERCENT && output[i * 2 + 1] == output[i * 2], "feedback reaches both channels at its own level");
	}
	sound_play(voices, (const uint8_t*)clip, sizeof(clip));
	memset(output, 0, sizeof(output));
	sound_mix(voices, output, SOUND_BLOCK);
	require(output[0] == (SOUND_BLOCK + 2) * SOUND_FEEDBACK_PERCENT && output[20] == 11 * SOUND_FEEDBACK_PERCENT,
			"a second press overlaps the first, which ends on its own");
	const int16_t loud[] = {30000, -30000};
	int16_t full[] = {30000, 30000, -30000, -30000};
	memset(voices, 0, sizeof(voices));
	sound_play(voices, (const uint8_t*)loud, sizeof(loud));
	sound_mix(voices, full, 2);
	require(full[0] == 32767 && full[3] == -32768, "feedback over a loud Guest is limited");
	puts("sound clock passed: continuity, latency, silence, recovery, counters");
	return 0;
}
