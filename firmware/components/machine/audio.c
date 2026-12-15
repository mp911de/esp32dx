#include <string.h>

#include "machine-internal.h"

static Machine* speaker_machine;

enum { SPEAKER_LEVEL = 3072 };

static void apply_next_level(MachineAudio* audio) {
	audio->mixed_level = audio->changes[audio->head].level;
	audio->head = (audio->head + 1) % AUDIO_CHANGES;
	audio->count--;
}

static void record_level_change(Machine* machine) {
	MachineAudio* audio = &machine->audio;
#ifdef I386_TIMING
	const uint32_t frame = (uint32_t)(cpu_clock(&machine->cpu) *
									  MACHINE_SOUND_RATE / machine->cpu.hz);
#else
	const uint64_t elapsed_ns =
		clock_now(&machine->cpu.timers) - machine->cpu.time_base_ns;
	const uint32_t frame =
		(uint32_t)(elapsed_ns / 1000 * MACHINE_SOUND_RATE / 1000000);
#endif
	const int level = audio->speaker_input * SPEAKER_LEVEL + audio->dac_input;
	const unsigned tail = audio->head + audio->count;
	AudioLevelChange* last = &audio->changes[(tail - 1) % AUDIO_CHANGES];
	if (audio->count && last->frame == frame) {
		last->level = level;
		return;
	}
	if (audio->count == AUDIO_CHANGES) {
		apply_next_level(audio);
	}
	audio->changes[tail % AUDIO_CHANGES] = (AudioLevelChange){frame, level};
	audio->count++;
}

static void dac_write(void* opaque, int level) {
	Machine* machine = opaque;
	if (machine->audio.dac_input != level) {
		machine->audio.dac_input = level;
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
}

void audio_reset(Machine* machine) {
	MachineAudio* audio = &machine->audio;
	audio->produced_frames = audio->playback_frame = 0;
	audio->speaker_input = audio->dac_input = audio->mixed_level = 0;
	audio->head = audio->count = 0;
	sb16_audio_boot(machine->pc->sb16, machine->cpu.time_base_ns);
}

bool machine_claim_guest_audio_block(Machine* machine) {
#ifdef I386_TIMING
	return machine_claim_audio_block(
		&machine->audio.produced_frames,
		machine->cpu.slices * machine->cpu.slice_us);
#else
	if (!machine_claim_audio_block(&machine->audio.produced_frames,
								   machine_clock_us() - machine->cpu.wall_us)) {
		return false;
	}
	timer_dispatch(&machine->cpu.timers);
	sb16_dma_sync(machine->pc->sb16);
	return true;
#endif
}

bool machine_claim_audio_block(uint64_t* produced_frames, uint64_t elapsed_us) {
	if (elapsed_us * MACHINE_SOUND_RATE / 1000000 - *produced_frames <
		MACHINE_SOUND_FRAMES) {
		return false;
	}
	*produced_frames += MACHINE_SOUND_FRAMES;
	return true;
}

uint64_t machine_missing_audio_frames(const Machine* machine) {
	return machine->audio.missing_frames;
}

void machine_sound(Machine* machine, int16_t* stereo, unsigned int frames) {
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
		for (int channel = 0; audio->mixed_level && channel < 2; channel++) {
			int16_t* sample = &stereo[frame * 2 + channel];
			const int sum = *sample + audio->mixed_level;
			*sample = (int16_t)(sum > INT16_MAX   ? INT16_MAX
								: sum < INT16_MIN ? INT16_MIN
												  : sum);
		}
	}
}
