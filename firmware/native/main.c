#include <signal.h>
#include <stdio.h>

#include "actions.h"
#include "audio.h"
#include "platform.h"
#include "report.h"

static volatile sig_atomic_t running = 1;

static void stop(int signal_number) {
	(void)signal_number;
	running = 0;
}

static void redraw(void* opaque, int x, int y, int width, int height) {
	(void)opaque;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

int main(int argc, char** argv) {
	Options options;
	int result = options_parse(&options, argc, argv);
	if (result) {
		return result;
	}
	uint32_t* pixels = bigmalloc(WIDTH * HEIGHT * sizeof(*pixels));
	TextScreen screen = {0};
	PC* pc = pc_new(redraw, NULL, (uint8_t*)pixels, &options.config);
	if (options.boot_order) {
		cmos_set(pc->cmos, 0x3d, (uint8_t)options.boot_order);
	}
	Audio audio;
	if (audio_open(&audio, pc, options.wav, options.sound_trace,
				   options.audio_frames)) {
		return 2;
	}
	load_bios_and_reset(pc);
	signal(SIGINT, stop);
	signal(SIGTERM, stop);
	pc->boot_start_time = get_uticks();
	uint64_t elapsed = 0;
	uint64_t next_capture_at = 0;
	int matched = 0;
	int virtual8086_seen = 0;
	int paging_seen = 0;
	int paged_virtual8086_seen = 0;
	CPUI386_State state;
	Actions actions = {
		.options = &options, .pc = pc, .pixels = pixels, .screen = &screen};
	SpeakerStats speaker = {.last_divisor = pit_get_initial_count(pc->pit, 2)};
	while (running && pc->shutdown_state != 8 &&
		   elapsed < options.timeout * 1000000ULL) {
		pc_step(pc);
		ps2_mouse_event(pc->mouse, 0, 0, 0, actions.mouse_buttons);
		cpui386_get_state(pc->cpu, &state);
		virtual8086_seen |= (state.flags & 0x20000) != 0;
		paging_seen |= (state.cr0 & 0x80000000U) != 0;
		paged_virtual8086_seen |=
			(state.flags & 0x20000) != 0 && (state.cr0 & 0x80000000U) != 0;
		speaker_observe(&speaker, pc);
		guest_clock_step();
		pc_vga_step(pc);
		elapsed = guest_time_us();
		if (audio_step(&audio, pc, elapsed, 0)) {
			audio_close(&audio);
			return 2;
		}
		if (elapsed < next_capture_at) {
			continue;
		}
		next_capture_at = elapsed + 16384;
		capture_text(pc, pixels, &screen);
		int result = actions_run(&actions, elapsed);
		if (result) {
			audio_close(&audio);
			return result;
		}
		matched = !options.run_for &&
				  actions.action_index == options.action_count &&
				  (options.expect_line ? contains_line(&screen, options.expect)
									   : contains(&screen, options.expect)) &&
				  (!options.absent || !contains(&screen, options.absent));
		if (matched) {
			break;
		}
	}
	if (options.run_for) {
		matched = elapsed >= options.timeout * 1000000ULL &&
				  actions.action_index == options.action_count && running &&
				  pc->shutdown_state != 8;
	}
	int audio_failed = audio_step(&audio, pc, elapsed, 1);
	audio_failed |= audio_close(&audio);
	if (audio_failed) {
		return 2;
	}
	return report_finish(&options, pc, pixels, &screen, matched, elapsed,
						 virtual8086_seen, paging_seen, paged_virtual8086_seen,
						 &speaker);
}
