#include <signal.h>
#include <stdio.h>

#include "machine-core.h"
#include "actions.h"
#include "audio.h"
#include "net-native.h"
#include "report.h"
#include "text-match.h"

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
	NativeNetwork network;
	if (net_native_options(&network, &argc, argv)) {
		return 2;
	}
	Options options;
	int result = options_parse(&options, argc, argv);
	if (result) {
		return result;
	}
	uint16_t* pixels = bigmalloc(WIDTH * HEIGHT * sizeof(*pixels));
	TextScreen screen = {0};
	Machine* machine = machine_new(&options.machine, redraw, NULL, pixels);
	if (!machine) {
		return 2;
	}
	net_native_attach(&network, machine);
	PC* pc = machine_pc(machine);
	const MachineSpeed* speed = machine_clock(machine);
	printf("Speed: %s %llu clocks per Guest second\n", speed->name,
		   (unsigned long long)speed->clock_hz);
	const MemoryWaits waits = machine_waits(machine);
	printf("Memory waits: read %u write %u\n", waits.read_wait,
		   waits.write_wait);
	Audio audio;
	if (audio_open(&audio, pc, options.wav, options.sound_trace)) {
		return 2;
	}
	audio.unsupported = options.unsupported_sound;
	signal(SIGINT, stop);
	signal(SIGTERM, stop);
	uint64_t elapsed = 0;
	uint64_t next_capture_at = 0;
	int matched = 0;
	int stopped = 0;
	int virtual8086_seen = 0;
	int paging_seen = 0;
	int paged_virtual8086_seen = 0;
	CPUI386_State state;
	Actions actions = {.options = &options,
					   .machine = machine,
					   .pixels = pixels,
					   .screen = &screen};
	actions_start(&actions);
	SpeakerStats speaker = {.last_divisor = pit_get_initial_count(pc->pit, 2)};
	MachineState machine_state = MACHINE_RUNNING;
	while (running && machine_state != MACHINE_OFF &&
		   elapsed < options.timeout * 1000000ULL) {
		if (net_native_step(&network)) {
			net_native_close(&network);
			audio_close(&audio);
			return 2;
		}
		machine_state = machine_step(machine);
		machine_draw(machine);
		elapsed = machine_clock_us();
		cpui386_get_state(pc->cpu, &state);
		const MachineStop shutdown = {"CPU shutdown", state.seg[1], state.ip,
									  false};
		const MachineStop* halt =
			options.end_on_shutdown && cpui386_shutdown(pc->cpu) ? &shutdown
			: machine_state == MACHINE_STOPPED ? machine_stop(machine)
											   : NULL;
		if (halt != NULL) {
			printf("Guest stopped: %s at %04X:%08X (%.6f Guest seconds)\n",
				   halt->reason, halt->cs, halt->ip,
				   (double)elapsed / 1000000.0);
			fflush(stdout);
			if (halt == &shutdown || !options.reset_on_stop) {
				stopped = 1;
				break;
			}
			machine_reset(machine);
			machine_state = MACHINE_RUNNING;
			printf("Guest reset (%.6f Guest seconds)\n",
				   (double)elapsed / 1000000.0);
			continue;
		}
		virtual8086_seen |= (state.flags & 0x20000) != 0;
		paging_seen |= (state.cr0 & 0x80000000U) != 0;
		paged_virtual8086_seen |=
			(state.flags & 0x20000) != 0 && (state.cr0 & 0x80000000U) != 0;
		speaker_observe(&speaker, pc);
		if (audio_step(&audio, machine, elapsed)) {
			audio_close(&audio);
			return 2;
		}
		if (actions_input(&actions, elapsed)) {
			audio_close(&audio);
			return 2;
		}
		if (elapsed < next_capture_at) {
			continue;
		}
		next_capture_at = elapsed + 16384;
		vga_refresh(pc->vga, pc->redraw, pc->redraw_data, 1);
		machine_capture_text(machine, &screen);
		int result = actions_run(&actions, elapsed);
		if (result) {
			audio_close(&audio);
			return result;
		}
		matched =
			!options.run_for && actions.action_index == options.action_count &&
			!actions.in_read &&
			(options.expect_line ? text_contains_line(&screen, options.expect)
								 : text_contains(&screen, options.expect)) &&
			(!options.absent || !text_contains(&screen, options.absent));
		if (matched) {
			break;
		}
	}
	if (options.run_for) {
		matched = elapsed >= options.timeout * 1000000ULL &&
				  actions.action_index == options.action_count &&
				  !actions.in_read && running &&
				  machine_state == MACHINE_RUNNING;
	}
	int audio_failed = audio_finish(&audio, machine, elapsed);
	printf("Sound shortfall: %llu frames\n",
		   (unsigned long long)machine_missing_audio_frames(machine));
	audio_failed |= audio_close(&audio);
	audio_failed |= net_native_close(&network);
	if (audio_failed) {
		return 2;
	}
	result = report_finish(&options, pc, pixels, &screen, matched, elapsed,
						   virtual8086_seen, paging_seen,
						   paged_virtual8086_seen, &speaker);
	return stopped && result != 2 ? 3 : result;
}
