#include "playback.h"

#include <string.h>

enum { PHASE = 65536, MAX_NUDGE = 328, LEVEL_SMOOTHING = 128 };

bool playback_is_silent(const int16_t* stereo, size_t frames) {
	for (size_t i = 0; i < frames * 2; i++) {
		if (stereo[i] != 0) {
			return false;
		}
	}
	return true;
}

void playback_downmix_mono(int16_t* stereo, size_t frames) {
	for (size_t i = 0; i < frames; i++) {
		const int16_t mono =
			(int16_t)(((int32_t)stereo[i * 2] + stereo[i * 2 + 1]) / 2);
		stereo[i * 2] = mono;
		stereo[i * 2 + 1] = mono;
	}
}

static void transition(Playback* sound) {
	sound->fade = SOUND_FADE;
	sound->origin[0] = sound->last[0];
	sound->origin[1] = sound->last[1];
}

void playback_enqueue(Playback* sound, const int16_t* stereo, size_t frames) {
	sound->counters.written += frames;
	if (frames > SOUND_CAPACITY - sound->count) {
		const size_t keep = frames < SOUND_TARGET ? frames : SOUND_TARGET;
		const size_t retained = SOUND_TARGET - keep;
		const size_t discard = sound->count - retained;
		sound->head = (sound->head + discard) % SOUND_CAPACITY;
		sound->count -= discard;
		if (sound->unfinished > sound->count) {
			sound->abandoned += sound->unfinished - sound->count;
			sound->unfinished = sound->count;
		}
		sound->counters.dropped += discard + frames - keep;
		sound->counters.overruns++;
		stereo += (frames - keep) * 2;
		frames = keep;
		sound->fraction = 0;
		transition(sound);
	}
	for (size_t i = 0; i < frames; i++) {
		const size_t at = (sound->head + sound->count++) % SOUND_CAPACITY;
		sound->frames[at][0] = stereo[i * 2];
		sound->frames[at][1] = stereo[i * 2 + 1];
	}
	sound->unfinished += frames;
	if (sound->count > sound->counters.peak) {
		sound->counters.peak = sound->count;
	}
}

static int16_t* unfinished_frame(Playback* sound, size_t index) {
	return sound
		->frames[(sound->head + sound->count - sound->unfinished + index) %
				 SOUND_CAPACITY];
}

bool playback_take_unfinished(Playback* sound, int16_t* stereo, size_t frames) {
	if (sound->abandoned == 0 && sound->unfinished < frames) {
		return false;
	}
	memset(stereo, 0, frames * PCM_FRAME_BYTES);
	for (size_t i = 0; sound->abandoned == 0 && i < frames; i++) {
		memcpy(&stereo[i * 2], unfinished_frame(sound, i), PCM_FRAME_BYTES);
	}
	return true;
}

void playback_finish(Playback* sound, const int16_t* stereo, size_t frames) {
	if (sound->abandoned != 0) {
		sound->abandoned -= frames;
		return;
	}
	for (size_t i = 0; i < frames; i++) {
		memcpy(unfinished_frame(sound, i), &stereo[i * 2], PCM_FRAME_BYTES);
	}
	sound->unfinished -= frames;
}

void playback_render(Playback* sound, int16_t* stereo, size_t frames) {
	if (!sound->playing) {
		sound->level = SOUND_TARGET * LEVEL_SMOOTHING;
	} else {
		sound->level +=
			((int32_t)sound->count * LEVEL_SMOOTHING - sound->level) /
			LEVEL_SMOOTHING;
	}
	int correction = (sound->level / LEVEL_SMOOTHING - SOUND_TARGET) * 2;
	if (correction > MAX_NUDGE) {
		correction = MAX_NUDGE;
	} else if (correction < -MAX_NUDGE) {
		correction = -MAX_NUDGE;
	}
	const uint32_t step = (uint32_t)(PHASE + correction);
	for (size_t i = 0; i < frames; i++) {
		const size_t finished = sound->count - sound->unfinished;
		if (!sound->playing && sound->count >= SOUND_TARGET && finished >= 2) {
			sound->playing = true;
			transition(sound);
		}
		const size_t advance = (sound->fraction + step) / PHASE;
		if (sound->playing && (finished < 2 || finished < advance + 1)) {
			sound->playing = false;
			sound->counters.underruns++;
			sound->counters.dropped += finished;
			sound->head = (sound->head + finished) % SOUND_CAPACITY;
			sound->count -= finished;
			sound->fraction = 0;
			transition(sound);
		}
		int32_t sample[2] = {0, 0};
		if (sound->playing) {
			const size_t next = (sound->head + 1) % SOUND_CAPACITY;
			for (unsigned channel = 0; channel < 2; channel++) {
				const int32_t first = sound->frames[sound->head][channel];
				const int32_t delta = sound->frames[next][channel] - first;
				sample[channel] =
					first + (int32_t)((int64_t)delta * sound->fraction / PHASE);
			}
			sound->fraction = (sound->fraction + step) % PHASE;
			sound->head = (sound->head + advance) % SOUND_CAPACITY;
			sound->count -= advance;
			sound->counters.consumed += advance;
		} else {
			sound->counters.silence++;
		}
		for (unsigned channel = 0; channel < 2; channel++) {
			if (sound->fade != 0) {
				sample[channel] =
					(sample[channel] * (SOUND_FADE - (int32_t)sound->fade) +
					 sound->origin[channel] * (int32_t)sound->fade) /
					SOUND_FADE;
			}
			sound->last[channel] = (int16_t)sample[channel];
			stereo[i * 2 + channel] = (int16_t)sample[channel];
		}
		if (sound->fade != 0) {
			sound->fade--;
		}
	}
	sound->counters.output += frames;
}
