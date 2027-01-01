typedef struct {
	u32 r[8], flags;
	u64 card;
	u32 faults, raised, instructions, calls, delivered;
	u64 built;
} RetraceStatusRun;

static GuestClock retrace_status_clock;
static u64 retrace_status_base;
static unsigned long retrace_status_from;
static u32 retrace_status_calls;

static u64 retrace_status_now(void* o) { return retrace_status_base + ((unsigned long)cpu->cycle - retrace_status_from) * 20000ull; }

static u32 retrace_status_read(void* vga, u32 port) {
	retrace_status_calls += port == BARTFILE_STATUS_PORT;
	return device_port_read(vga, port);
}

static u8 retrace_status_in(void* o, int port) { return retrace_status_read(shown, port); }
static void retrace_status_write(void* vga, u32 port, u32 value) {
	retrace_status_calls += port == BARTFILE_SEQUENCER_PORT + 1;
	device_port_write(vga, port, value);
}

static void retrace_status_out(void* o, int port, u8 v) { retrace_status_write(shown, port, v); }

static RetraceStatusRun retrace_status_run(int slice, int interrupt, u32 event) {
	if (the->flat) protect();
	start();
	if (the->flat) {
		memcpy(memory + RETRACE_STATUS_DENIED_HANDLER, retrace_status_denied_handler, sizeof retrace_status_denied_handler);
		memcpy(memory + RETRACE_STATUS_DENIED_FAULT, retrace_status_denied_fault, sizeof retrace_status_denied_fault);
		AOT_M32(memory + RETRACE_STATUS_DENIED_LOG) = 0;
		for (int i = 0; i < 2; i++) {
			const u32 no = i ? 13 : FLAT_VECTOR, to = i ? RETRACE_STATUS_DENIED_FAULT : RETRACE_STATUS_DENIED_HANDLER;
			AOT_M32(memory + GATES + no * 8) = SYSTEM_CODE << 16 | (to & 0xffff);
			AOT_M32(memory + GATES + no * 8 + 4) = (to & 0xffff0000) | 0x8e00;
		}
	} else {
		AOT_M32(memory + REAL_VECTOR * 4) = the->segment << 16 | (0x100 + RETRACE_STATUS_HANDLER);
		AOT_M16(memory + RETRACE_STATUS_EVENT) = event >> 16;
		memory[RETRACE_STATUS_EVENT + 2] = (u8)event;
	}
	device_port_write(shown, BARTFILE_SEQUENCER_PORT, BARTFILE_SEQUENCER_MASK);
	device_port_write(shown, BARTFILE_SEQUENCER_PORT + 1, 15);
	VgaWindow* const w = vga_window(shown);
	device_port_write(shown, 0x3c2, 0x63);
	w->flip_flop = 0;
	device_port_write(shown, 0x3c0, 0x20);
	w->flip_flop = 0;
	w->status = 0;
	retrace_status_base += 6666000ull * 8333;
	const unsigned long from = retrace_status_from = (unsigned long)cpu->cycle;
	const u64 built = bart_rv_retired;
	retrace_status_calls = 0;
	RetraceStatusRun r = {0};
	bool finished = false;
	for (int i = 0; i < 2 * RETRACE_STATUS_STEPS && !finished; i++) {
		const int left = interrupt - (int)((unsigned long)cpu->cycle - from);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0 && !cpu->intr) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		clock_release(&retrace_status_clock);
		cpui386_step(cpu, left > 0 && left < slice ? left : slice);
		finished = cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0);
	}
	if (cpu->shutdown || !finished) fail("%s: the program stops at %x", the->name, cpu->ip);
	refresh_flags(cpu);
	clock_release(&retrace_status_clock);
	w->hold.from = 0;
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags & ~AF;
	r.card = sum_up(w, sizeof *w & ~7u);
	r.faults = the->flat ? AOT_M32(memory + RETRACE_STATUS_DENIED_LOG) : 0;
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	r.calls = retrace_status_calls;
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	r.built = bart_rv_retired - built;
	return r;
}

enum { RETRACE_STATUS_EVENTS = 4 };
static const u32 retrace_status_event[RETRACE_STATUS_EVENTS] = {0x3c20062, 0x3c20063, 0x3c00025, 0x3c80000};
static RetraceStatusRun retrace_status_plain, retrace_status_want[RETRACE_STATUS_EVENTS][RETRACE_STATUS_STEPS];

static bool leave_retrace_status_matches(void) {
	static u32 turn;
	const u32 event = the->flat ? 0 : turn++ % RETRACE_STATUS_EVENTS;
	const RetraceStatusRun r = retrace_status_run(RETRACE_STATUS_STEPS, LEAVE_ANYWHERE, retrace_status_event[event]);
	const RetraceStatusRun* const want = retrace_status_want[event];
	u32 last = 0;
	for (int i = 0; i < RETRACE_STATUS_STEPS; i++) {
		if (want[i].instructions && want[i].delivered == r.delivered) return !memcmp(&r, &want[i], offsetof(RetraceStatusRun, raised));
		if (want[i].delivered > last) last = want[i].delivered;
	}
	return r.delivered > last && r.r[3] == retrace_status_plain.r[3];
}

static int retrace_status_check(char** argv, const struct Case* polled) {
	const u32* const event = retrace_status_event;
	RetraceStatusRun(*const want)[RETRACE_STATUS_STEPS] = retrace_status_want;
	const int events = polled->flat ? 1 : RETRACE_STATUS_EVENTS;
	the = polled;
	enter_work();
	CPU_CB* const cb = new_cpu();
	cb->io_read8 = retrace_status_in;
	cb->io_write8 = retrace_status_out;
	retrace_status_clock = (GuestClock){.counter = &cpu->cycle, .ticks_per_ms = 50, .sample = retrace_status_now};
	shown = vga_init(calloc(1, VIDEO_BYTES), VIDEO_BYTES, calloc(1, 1 << 20), 800, 480, &retrace_status_clock, NULL, NULL);
	probe_vga = shown;
	probe_window = vga_window(shown);
	probe_port_read = retrace_status_read;
	probe_port_write = retrace_status_write;
	const RetraceStatusRun plain = retrace_status_plain = retrace_status_run(1, -1, 0);
	int last = 0, other = 0;
	for (int e = 0; e < events; e++)
		for (int at = 0; at < RETRACE_STATUS_STEPS; at++) {
			const RetraceStatusRun r = retrace_status_run(RETRACE_STATUS_STEPS, at, event[e]);
			if (r.raised >= plain.instructions) break;
			want[e][r.raised] = r;
			if (r.raised + RETRACE_STATUS_WARM >= plain.instructions) continue;
			last = (int)r.raised;
			other += r.faults || r.r[3] != plain.r[3] || r.card != plain.card;
		}
	if (bart_calls) fail("the reference runs translated");
	if (the->flat) translate_flat(argv);
	else {
		add_bytes(the->file, the->code, the->size);
		run(0, (char*[]){argv[1], "status.com", NULL});
		run(0, (char*[]){argv[2], "status.com.cle", "-o", "p.ir", NULL});
		limit_lateness("p.ir");
		build_module((char*[]){argv[3], "--backend=direct", "status.com.cle", "p.ir", "-o", "status.bart", NULL});
		find_programs();
	}
	RetraceStatusRun now;
	for (int i = 0; i < 64 && !bart_calls; i++) retrace_status_run(RETRACE_STATUS_STEPS, -1, 0);
	for (int i = 0; i < RETRACE_STATUS_WARM; i++) now = retrace_status_run((int)plain.instructions, -1, 0);
	int slices = 0, interrupts = 0, unknown = 0, tried = 0;
	for (int slice = 1; slice <= RETRACE_STATUS_SLICES; slice++) {
		const RetraceStatusRun r = retrace_status_run(slice, -1, 0);
		slices += memcmp(&r, &plain, offsetof(RetraceStatusRun, raised)) != 0;
	}
	for (int e = 0; e < events; e++)
		for (int at = 1; at < last; at++) {
			const RetraceStatusRun r = retrace_status_run(RETRACE_STATUS_STEPS, at, event[e]);
			note_lateness(r.raised, at);
			if (r.raised > (u32)last) continue;
			tried++;
			unknown += !want[e][r.raised].instructions;
			interrupts += memcmp(&r, &want[e][r.raised], offsetof(RetraceStatusRun, raised)) != 0;
		}
	const bool right = !memcmp(&now, &plain, offsetof(RetraceStatusRun, raised)) && !slices && !interrupts && !unknown && last && other && latest <= late_limit;
	printf("%s: %s, %d of %d slices differ, %d of %d interrupts differ, %d unknown, %d of them change the result, at most %u of %u clocks late\n", the->name, right ? "ok" : "wrong", slices, RETRACE_STATUS_SLICES, interrupts, tried, unknown, other, latest, late_limit);
	const int asked = leave_check_everywhere(the->name, leave_retrace_status_matches, now.built, 23);
	const bool short_enough = now.calls <= (the->flat ? RETRACE_STATUS_DENIED_CALLS : RETRACE_STATUS_CALLS) && now.built <= (the->flat ? RETRACE_STATUS_DENIED_MOST : RETRACE_STATUS_MOST);
	printf("%s: %s, %u of %u accesses ask the card, %llu RISC-V instructions for %u x86 instructions\n", the->name, short_enough ? "ok" : "wrong", now.calls, plain.calls, now.built, now.instructions);
	return !right || !short_enough || asked;
}
