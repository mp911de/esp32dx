#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	RATE = 44100,
	WINDOW = 2048,
	HOP = 1024,
	NEAR = 66,
	FINE = 132,
	COARSE = 8,
	COARSE_WINDOW = RATE / COARSE,
	JUMP = RATE / 1000,
	START = 10 * RATE,
};

static const double MATCH = 0.6, RESIDUE = 0.4, LOUD = 0.25;

typedef struct {
	float* at;
	long count;
} Sound;

static void* need(void* memory) {
	if (memory == NULL) {
		(void)fprintf(stderr, "FAIL line-out: out of memory\n");
		exit(2);
	}
	return memory;
}

static uint32_t little(const uint8_t* at, int bytes) {
	uint32_t value = 0;
	for (int i = bytes - 1; i >= 0; i--) {
		value = value << 8 | at[i];
	}
	return value;
}

static Sound stretch(const float* from, long count, double step) {
	Sound to = {.count = (long)((double)(count - 1) / step)};
	to.at = need(calloc((size_t)to.count + 1, sizeof(float)));
	for (long i = 0; i < to.count; i++) {
		const double place = (double)i * step;
		const long whole = (long)place;
		const float part = (float)(place - (double)whole);
		to.at[i] = from[whole] + (from[whole + 1] - from[whole]) * part;
	}
	return to;
}

static Sound load(const char* path) {
	FILE* file = fopen(path, "rb");
	uint8_t head[12];
	if (file == NULL || fread(head, 1, 12, file) != 12 ||
		memcmp(head + 8, "WAVE", 4) != 0) {
		(void)fprintf(stderr, "FAIL line-out: %s is no WAV\n", path);
		exit(2);
	}
	uint32_t channels = 0, rate = 0, bits = 0;
	Sound sound = {0};
	uint8_t chunk[8];
	while (sound.at == NULL && fread(chunk, 1, 8, file) == 8) {
		const uint32_t size = little(chunk + 4, 4);
		if (memcmp(chunk, "fmt ", 4) == 0 && size >= 16) {
			uint8_t format[16];
			if (fread(format, 1, 16, file) != 16) {
				break;
			}
			channels = little(format + 2, 2);
			rate = little(format + 4, 4);
			bits = little(format + 14, 2);
			(void)fseek(file, (long)(size - 16 + (size & 1)), SEEK_CUR);
		} else if (memcmp(chunk, "data", 4) == 0 && channels != 0) {
			uint8_t* bytes = need(malloc((size_t)size + 1));
			const size_t got = fread(bytes, 1, size, file);
			const long frames = (long)(got / (2 * (size_t)channels));
			float* mono = need(calloc((size_t)frames + 1, sizeof(float)));
			for (long i = 0; i < frames; i++) {
				float sum = 0;
				for (uint32_t c = 0; c < channels; c++) {
					sum += (float)(int16_t)little(
						bytes + ((size_t)i * channels + c) * 2, 2);
				}
				mono[i] = sum / (float)channels;
			}
			free(bytes);
			sound = frames > 1 ? stretch(mono, frames, rate / (double)RATE)
							   : (Sound){0};
			free(mono);
		} else {
			(void)fseek(file, (long)(size + (size & 1)), SEEK_CUR);
		}
	}
	(void)fclose(file);
	if (sound.at == NULL || bits != 16 || sound.count < 4L * RATE) {
		(void)fprintf(stderr,
					  "FAIL line-out: %s needs 16-bit samples and 4 s\n", path);
		exit(2);
	}
	return sound;
}

static void high_pass(Sound* sound) {
	const double keep = 1.0 - 2 * 3.14159265358979 * 150 / RATE;
	double last = sound->at[0], out = 0;
	for (long i = 0; i < sound->count; i++) {
		const double now = sound->at[i];
		out = keep * (out + now - last);
		last = now;
		sound->at[i] = (float)out;
	}
}

static double match(const float* a, const float* b, long count) {
	double ab = 0, aa = 1e-9, bb = 1e-9;
	for (long i = 0; i < count; i++) {
		ab += (double)a[i] * b[i];
		aa += (double)a[i] * a[i];
		bb += (double)b[i] * b[i];
	}
	return ab / sqrt(aa * bb);
}

static double level(const float* at, long count) {
	double sum = 0;
	for (long i = 0; i < count; i++) {
		sum += (double)at[i] * at[i];
	}
	return sqrt(sum / (double)count);
}

static double best_lag(const Sound* card, const Sound* line, long at, long lag,
					   long reach, long count, int sign, long* found) {
	double best = 0;
	for (long offset = -reach; offset <= reach; offset++) {
		const long place = at + lag + offset;
		if (place < 0 || place + count > line->count) {
			continue;
		}
		const double now = match(card->at + at, line->at + place, count);
		if (sign == 0 ? fabs(now) > fabs(best) : now * sign > best * sign) {
			best = now;
			*found = lag + offset;
		}
	}
	return sign == 0 ? best : best * sign;
}

static double gain(const float* card, const float* line, long count) {
	double both = 0, own = 1e-9;
	for (long i = 0; i < count; i++) {
		both += (double)card[i] * line[i];
		own += (double)card[i] * card[i];
	}
	return both / own;
}

static double residue(const float* card, const float* line, double scale,
					  long count) {
	double sum = 0;
	for (long i = 0; i < count; i++) {
		const double off = line[i] / scale - card[i];
		sum += off * off;
	}
	return sqrt(sum / (double)count);
}

static Sound coarse(const Sound* sound) {
	Sound small = {.count = sound->count / COARSE};
	small.at = need(calloc((size_t)small.count + 1, sizeof(float)));
	for (long i = 0; i < small.count; i++) {
		for (long k = 0; k < COARSE; k++) {
			small.at[i] += sound->at[i * COARSE + k];
		}
	}
	return small;
}

static bool compare(const Sound* card, const Sound* line, char* report,
					size_t capacity) {
	const Sound small_card = coarse(card), small_line = coarse(line);
	const long start = RATE;
	long lag = 0;
	const double first = best_lag(&small_card, &small_line, start / COARSE, 0,
								  START / COARSE, COARSE_WINDOW, 0, &lag);
	free(small_card.at);
	free(small_line.at);
	lag *= COARSE;
	const int sign = first < 0 ? -1 : 1;
	if (fabs(first) < MATCH) {
		(void)snprintf(
			report, capacity,
			"the recording does not hold the sound of the card, best "
			"match %.2f",
			first);
		return false;
	}
	const double whole = level(card->at, card->count);
	const double loud = whole * LOUD;
	long began = 0, ended = 0, checked = 0;
	for (long at = start; at + WINDOW + FINE < card->count &&
						  at + lag + WINDOW + NEAR + FINE < line->count;
		 at += HOP) {
		const double second = (double)at / RATE;
		if (level(card->at + at, WINDOW) < loud) {
			continue;
		}
		long now = lag;
		const double near =
			best_lag(card, line, at, lag, NEAR, WINDOW, sign, &now);
		if (near < MATCH || (checked != 0 && labs(now - lag) > JUMP)) {
			(void)snprintf(report, capacity,
						   "at %.3f s the line-out breaks, match %.2f, moved "
						   "by %+.2f ms",
						   second, near, (double)(now - lag) * 1000 / RATE);
			return false;
		}
		const double scale = gain(card->at + at, line->at + at + now, WINDOW);
		for (long inner = at; inner < at + HOP; inner += FINE / 2) {
			double least = INFINITY;
			for (long fine = now - 2; fine <= now + 2; fine++) {
				least =
					fmin(least, residue(card->at + inner,
										line->at + inner + fine, scale, FINE));
			}
			if (least > whole * RESIDUE) {
				(void)snprintf(report, capacity,
							   "at %.3f s a piece of 3 ms is missing or wrong",
							   (double)inner / RATE);
				return false;
			}
		}
		lag = now;
		if (checked++ == 0) {
			began = lag;
		}
		ended = at;
	}
	if (checked < 2L * RATE / HOP) {
		(void)snprintf(report, capacity, "only %ld windows hold sound",
					   checked);
		return false;
	}
	(void)snprintf(report, capacity,
				   "%.1f s of line-out follow the card, clocks differ by %+.0f "
				   "parts per million",
				   (double)(ended - start) / RATE,
				   (double)(lag - began) * 1e6 / (double)(ended - start));
	return true;
}

typedef enum { GOOD, SILENT, REMOVED, REPEATED, REPLACED } Damage;

static Sound line_like(const Sound* card, Damage damage) {
	const long before = RATE * 3 / 4, piece = FINE;
	long at = card->count / 2;
	while (level(card->at + at, piece) < 1 ||
		   residue(card->at + at, card->at + at - piece, 1, piece) <
			   level(card->at, card->count)) {
		at++;
	}
	Sound raw = {.count = card->count + before + piece};
	raw.at = need(calloc((size_t)raw.count + 1, sizeof(float)));
	uint32_t seed = 386;
	long from = 0;
	for (long i = before; i < raw.count; i++, from++) {
		if (from == at && damage == REMOVED) {
			from += piece;
		} else if (from == at && damage == REPEATED) {
			from -= piece;
			damage = GOOD;
		}
		float value = from < card->count ? card->at[from] : 0;
		if (from >= at && from < at + piece) {
			value = damage == SILENT     ? 0
					: damage == REPLACED ? card->at[from - piece]
										 : value;
		}
		raw.at[i] = value * -0.3F;
	}
	for (long i = 0; i < raw.count; i++) {
		seed = seed * 1664525U + 1013904223U;
		raw.at[i] += (float)((int)(seed >> 24) - 128) * 0.05F;
	}
	const Sound line = stretch(raw.at, raw.count, 1.00006);
	free(raw.at);
	return line;
}

int main(int argc, char** argv) {
	char report[256];
	if (argc == 3 && strcmp(argv[1], "--self-test") == 0) {
		static const char* const names[] = {
			"an undamaged line-out", "3 ms of silence", "3 ms removed",
			"3 ms repeated", "3 ms replaced by the 3 ms before"};
		Sound card = load(argv[2]);
		bool right = true;
		for (int damage = GOOD; damage <= REPLACED; damage++) {
			Sound line = line_like(&card, (Damage)damage);
			Sound clean = {.count = card.count};
			clean.at = need(malloc((size_t)card.count * sizeof(float)));
			memcpy(clean.at, card.at, (size_t)card.count * sizeof(float));
			high_pass(&clean);
			high_pass(&line);
			const bool passed = compare(&clean, &line, report, sizeof(report));
			const bool expected = passed == (damage == GOOD);
			(void)printf("%s %s: %s\n", expected ? "ok  " : "FAIL",
						 names[damage], report);
			right = right && expected;
			free(line.at);
			free(clean.at);
		}
		free(card.at);
		return right ? 0 : 1;
	}
	if (argc != 3) {
		(void)fprintf(stderr,
					  "Usage: lineout-compare CARD_WAV LINE_WAV | "
					  "lineout-compare --self-test CARD_WAV\n");
		return 2;
	}
	Sound card = load(argv[1]);
	Sound line = load(argv[2]);
	high_pass(&card);
	high_pass(&line);
	const bool passed = compare(&card, &line, report, sizeof(report));
	(void)printf("%s line-out: %s\n", passed ? "ok  " : "FAIL", report);
	free(card.at);
	free(line.at);
	return passed ? 0 : 1;
}
