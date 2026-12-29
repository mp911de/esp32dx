#include <string.h>

#include "fm.h"
#include "machine-internal.h"
#include "pcm.h"
#include "sb16.h"
#ifdef MACHINE_OPTICAL
#include "cdda.h"
#endif
#ifdef ESP386_MT32
#include "mt32.h"

static void midi_out(void* opaque, uint8_t byte) {
	(void)opaque;
	mt32_midi(byte);
}
#endif

static Machine* speaker_machine;

enum { SPEAKER_LEVEL = 3072 };

static void apply_next_level(MachineAudio* audio) {
	memcpy(audio->mixed_level, audio->changes[audio->head].level,
		   sizeof(audio->mixed_level));
	audio->head = (audio->head + 1) % AUDIO_CHANGES;
	audio->count--;
}

static void record_level_change(Machine* machine) {
	MachineAudio* audio = &machine->audio;
#ifdef MACHINE_TIME_FROM_STEPS
	const uint32_t frame =
		(uint32_t)(cpu_clock(&machine->cpu) * PCM_RATE / machine->cpu.hz);
#else
	const uint64_t elapsed_ns =
		clock_now(&machine->cpu.timers) - machine->cpu.time_base_ns;
	const uint32_t frame = (uint32_t)(elapsed_ns / 1000 * PCM_RATE / 1000000);
#endif
	const int speaker = audio->speaker_input * SPEAKER_LEVEL;
	const AudioLevelChange change = {
		frame, {speaker + audio->dac_input[0], speaker + audio->dac_input[1]}};
	const unsigned tail = audio->head + audio->count;
	AudioLevelChange* last = &audio->changes[(tail - 1) % AUDIO_CHANGES];
	if (audio->count && last->frame == frame) {
		*last = change;
		return;
	}
	if (audio->count == AUDIO_CHANGES) {
		apply_next_level(audio);
	}
	audio->changes[tail % AUDIO_CHANGES] = change;
	audio->count++;
}

static void dac_write(void* opaque, int left, int right) {
	Machine* machine = opaque;
	int* input = machine->audio.dac_input;
	if (input[0] != left || input[1] != right) {
		input[0] = left;
		input[1] = right;
		record_level_change(machine);
	}
}

void machine_speaker_write(void* speaker, uint32_t value) {
	pcspk_ioport_write(speaker, value);
	Machine* machine = speaker_machine;
	const int input = (value & 3) == 2;
	if (machine && machine->pc->pcspk == speaker &&
		input != machine->audio.speaker_input) {
		machine->audio.speaker_input = input;
		record_level_change(machine);
	}
}

void audio_attach(Machine* machine) {
	speaker_machine = machine;
	sb16_set_dac(machine->pc->sb16, dac_write, machine);
#ifdef ESP386_MT32
	if (mt32_ready()) {
		machine->pc->midi_out = midi_out;
	}
#endif
}

void audio_reset(Machine* machine) {
#ifdef MACHINE_OPTICAL
	cdda_stop();
#endif
#ifdef ESP386_MT32
	mt32_reset();
#endif
	MachineAudio* audio = &machine->audio;
	audio->produced_frames = audio->playback_frame = 0;
	audio->speaker_input = 0;
	memset(audio->dac_input, 0, sizeof(audio->dac_input));
	memset(audio->mixed_level, 0, sizeof(audio->mixed_level));
	audio->head = audio->count = 0;
	sb16_audio_boot(machine->pc->sb16, machine->cpu.time_base_ns);
}

bool machine_claim_guest_audio_block(Machine* machine) {
#ifdef MACHINE_TIME_FROM_STEPS
	return machine_claim_audio_block(
		&machine->audio.produced_frames,
		machine->cpu.slices * machine->cpu.slice_us);
#else
	if (!machine_claim_audio_block(&machine->audio.produced_frames,
								   cpu_elapsed_us(&machine->cpu))) {
		return false;
	}
	timer_dispatch(&machine->cpu.timers);
	sb16_dma_sync(machine->pc->sb16);
	return true;
#endif
}

bool machine_claim_audio_block(uint64_t* produced_frames, uint64_t elapsed_us) {
	if (elapsed_us * PCM_RATE / 1000000 - *produced_frames <
		MACHINE_SOUND_FRAMES) {
		return false;
	}
	*produced_frames += MACHINE_SOUND_FRAMES;
	return true;
}

uint64_t machine_missing_audio_frames(const Machine* machine) {
	return machine->audio.missing_frames;
}

static void add(int16_t* sample, int level) {
	const int sum = *sample + level;
	*sample = (int16_t)(sum > INT16_MAX   ? INT16_MAX
						: sum < INT16_MIN ? INT16_MIN
										  : sum);
}

void machine_mix_audio(Machine* machine, int16_t* stereo, unsigned int frames) {
	MachineAudio* audio = &machine->audio;
	memset(stereo, 0, (size_t)frames * 4);
	for (unsigned int done = 0; done < frames;) {
		unsigned int count = frames - done < TINY386_MIXER_FRAMES
								 ? frames - done
								 : TINY386_MIXER_FRAMES;
		unsigned int written = mixer_callback(
			machine->pc, (uint8_t*)(stereo + done * 2), (int)count * 4);
		audio->missing_frames += count - written;
		done += count;
	}
	for (unsigned int frame = 0; frame < frames; frame++) {
		while (audio->count &&
			   audio->playback_frame - audio->changes[audio->head].frame <=
				   INT32_MAX) {
			apply_next_level(audio);
		}
		audio->playback_frame++;
		for (int channel = 0; channel < 2; channel++) {
			const int level = audio->mixed_level[channel];
			if (!level) {
				continue;
			}
			add(&stereo[frame * 2 + channel], level);
		}
	}
#ifdef MACHINE_OPTICAL
	cdda_mix(stereo, frames);
#endif
#ifdef ESP386_MT32
	mt32_mix(stereo, frames);
#endif
}

void machine_mix_synthesizers(const Machine* machine, int16_t* stereo,
							  unsigned int frames) {
	const uint16_t* gain = sb16_midi_gain(machine->pc->sb16);
	int16_t mono[TINY386_MIXER_FRAMES];
	for (unsigned int done = 0; done < frames; done += TINY386_MIXER_FRAMES) {
		fm_render(machine->pc->adlib, mono, TINY386_MIXER_FRAMES);
		for (unsigned int i = 0; i < TINY386_MIXER_FRAMES * 2; i++) {
			add(&stereo[done * 2 + i],
				sb16_at_volume(mono[i / 2], gain[i & 1]));
		}
	}
}
