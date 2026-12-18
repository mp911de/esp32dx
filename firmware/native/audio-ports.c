#include "audio.h"
#include "sound-events.h"

#include <stdlib.h>
#include <string.h>

static FILE* trace_file;
static int trace_data;
static PC* trace_pc;
static unsigned opl_reg;
static unsigned long unsupported_requests;

void audio_trace_set(FILE* trace, PC* pc) {
	trace_file = trace;
	trace_data = trace && getenv("ESP386DX_TRACE_MIXER");
	trace_pc = pc;
	opl_reg = 0;
	unsupported_requests = 0;
}

static void clocked(void) {
	uint64_t clocks = 0;
	uint64_t hz = 0;
	(void)machine_guest_clock(&clocks, &hz);
	fprintf(trace_file, ",%llu,%llu\n", (unsigned long long)clocks,
			(unsigned long long)hz);
}

void native_sound_data(const char* kind, const unsigned char* data, int bytes) {
	if (!trace_data) {
		return;
	}
	static const char hex[] = "0123456789abcdef";
	fprintf(trace_file, "%s,%u,0,0,0,", kind, get_uticks());
	for (int i = 0; i < bytes; i++) {
		fputc(hex[data[i] >> 4], trace_file);
		fputc(hex[data[i] & 15], trace_file);
	}
	fputs(",0,0,0,,,,,,,", trace_file);
	clocked();
}

static void record(unsigned int port, unsigned int value) {
	if (trace_file) {
		fprintf(trace_file, "io,%u,0,0,%u,%u,%d,%d,%d,,,,,,,", get_uticks(), port,
				value, pcspk_get_active_out(trace_pc->pcspk),
				pit_get_initial_count(trace_pc->pit, 2),
				pit_get_mode(trace_pc->pit, 2));
		clocked();
	}
}

void native_pit_write(void* pit, uint32_t port, uint32_t value) {
	i8254_ioport_write(pit, port, value);
	record(port, value);
}

void native_speaker_write(void* speaker, uint32_t value) {
	machine_speaker_write(speaker, value);
	record(0x61, value);
}

void audio_trace_mix(uint64_t frame, unsigned int count) {
	if (trace_file) {
		fprintf(trace_file, "mix,%u,%llu,%u,0,0,%d,%d,%d,,,,,,,", get_uticks(),
				(unsigned long long)frame, count,
				pcspk_get_active_out(trace_pc->pcspk),
				pit_get_initial_count(trace_pc->pit, 2),
				pit_get_mode(trace_pc->pit, 2));
		clocked();
	}
}

unsigned long audio_trace_unsupported(void) {
	return unsupported_requests;
}

static void dma_event(unsigned port, unsigned value, unsigned channel) {
	if (channel == 8) {
		fprintf(trace_file, "dma,%u,0,0,%u,%u,0,0,0,,,,,,,", get_uticks(), port, value);
		clocked();
		return;
	}
	const unsigned high = channel >> 2;
	const I8257State* dma = high ? trace_pc->isa_hdma : trace_pc->isa_dma;
	const I8257Regs* r = &dma->regs[channel & 3];
	unsigned address = ((r->pageh & 127u) << 24) |
					   ((r->page & (255u << high)) << 16) | (r->base[0] << high);
	fprintf(trace_file, "dma,%u,0,0,%u,%u,0,0,0,,,%u,%u,%u,%u,",
			get_uticks(), port, value, channel, address,
			(r->base[1] + 1u) << high, r->mode);
	clocked();
}

void native_sound_event(const char* kind, unsigned port, unsigned value,
						unsigned reg, int unsupported) {
	if (!trace_pc) {
		return;
	}
	unsigned request = value;
	if (!strcmp(kind, "port")) {
		if (!(port >= 0x220 && port <= 0x22f) && !(port >= 0x388 && port <= 0x38b)) {
			return;
		}
		request = port;
		unsupported = unsupported && (trace_pc->sound == SOUND_SB16 ||
									  trace_pc->sound == SOUND_SBPRO);
	} else if (!strncmp(kind, "mixer-", 6)) {
		request = reg;
		unsupported = unsupported && reg != 0x0e;
	}
	if (unsupported) {
		CPUI386_State state;
		cpui386_get_state(trace_pc->cpu, &state);
		fprintf(stderr, "Unsupported sound %s %#x at %04x:%08x\n", kind,
				request, state.seg[1], state.ip);
		unsupported_requests++;
	}
	if (!trace_file) {
		return;
	}
	if (!strcmp(kind, "dma")) {
		dma_event(port, value, reg);
		return;
	}
	if (!strcmp(kind, "opl")) {
		if (!(port & 1)) {
			opl_reg = value;
			return;
		}
		reg = opl_reg;
	}
	int dsp = !strcmp(kind, "dsp");
	uint64_t now = clock_now(trace_pc->clock);
	fprintf(trace_file, "%s,%u,0,0,%u,%u,0,0,0,%u,%u,,,,,%llu", kind,
			(unsigned)(now / 1000), port, value, dsp ? 0 : reg, dsp ? reg : 0,
			(unsigned long long)now);
	clocked();
}
