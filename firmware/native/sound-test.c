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
	require(sound_gain(100) == 191 && sound_gain(76) == 167 && sound_gain(0) == 91,
		"volume 0.5dB steps and -12dB default");
	Sound sound = {0};
	int16_t input[SOUND_BLOCK * 2];
	int16_t output[SOUND_BLOCK * 2];
	Sound delay = {0};
	for (unsigned tick = 0; tick < 20; tick++) {
		for (unsigned i = 0; i < SOUND_BLOCK; i++) {
			input[i * 2] = (int16_t)(1000 + tick * SOUND_BLOCK + i);
			input[i * 2 + 1] = input[i * 2];
		}
		sound_write(&delay, input, SOUND_BLOCK);
		sound_read(&delay, output, SOUND_BLOCK);
		if (tick >= 4) {
			for (unsigned i = 0; i < SOUND_BLOCK; i++) {
				require(output[i * 2] == (int16_t)(1000 + tick * SOUND_BLOCK + i - 384),
					"FIFO output age exactly 384 frames after prime");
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
			require(sound.count < 856, "drift delay below 19.41 ms");
		}
	}
	require(audible > 7000000, "audible drift output");
	require(sound.counters.overruns == 0 && sound.counters.underruns == 0,
			"wandering clocks need no drop or restart");
	printf("clock 174.15s wandering +/-2500ppm peak=%zu frames, drops=%llu underruns=%llu\n",
		   sound.counters.peak, (unsigned long long)sound.counters.dropped,
		   (unsigned long long)sound.counters.underruns);
	for (unsigned block = 0; block < 20; block++) {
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
	for (unsigned block = 0; block < 20; block++) {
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
	puts("sound clock passed: continuity, latency, silence, recovery, counters");
	return 0;
}
