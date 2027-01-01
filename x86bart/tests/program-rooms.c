static DosProgram* room_twin_of_program(const DosProgram* c) {
	const size_t size = sizeof *c + c->nsign * sizeof *c->sign;
	DosProgram* const twin = memcpy(malloc(size), c, size);
	static DosProgram other[PROGRAM_SLOTS];
	twin->ran = twin->lately = 0;
	twin->met = NULL;
	release_all();
	for (int i = 0; i < PROGRAM_SLOTS; i++) {
		other[i] = (DosProgram){.path = "other", .lately = 1u << 31};
		if (i != HELD) program_slot[i].owner = &other[i];
	}
	return twin;
}

static int room_goes_in_turns(const Result* want) {
	enum { SOON = PROGRAM_WAIT + 2 * PROGRAM_AGAIN, TICKS = 3 };
	DosProgram* c = programs;
	while (!strstr(c->path, "glue")) c = c->next;
	DosProgram* const twin = room_twin_of_program(c);
	u32 differ = 0, loads = 0, soon[2] = {0};
	bool good = true;
	twin->ran = 2 * HELD * SLICE;
	program_open(cpu, twin);
	c->ran = c->lately = 0;
	for (int turn = 0; turn < 2; turn++) {
		for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
		good &= twin->slot && !c->slot;
		for (const u32 from = (u32)cpu->cycle; (u32)cpu->cycle - from < TICKS * PROGRAM_LATELY;) {
			const Result r = run_program(SLICE, -1);
			differ += !same(&r, want);
			loads += !twin->slot || c->slot;
			twin->ran = c->ran;
			twin->lately = c->lately;
		}
		twin->ran = twin->lately = 0;
		for (const u32 from = (u32)cpu->cycle; !c->slot && soon[turn] < PROGRAM_LATELY; soon[turn] = (u32)cpu->cycle - from) {
			const Result r = run_program(SLICE, -1);
			differ += !same(&r, want);
		}
		good &= c->slot && !twin->slot && soon[turn] <= SOON && run_program(SLICE, -1).interpreted <= the->away;
		for (int i = 0; i < SLICE; i++) {
			const Result r = run_program(SLICE, -1);
			differ += !same(&r, want);
			twin->ran = c->ran;
			twin->lately = c->lately;
			program_open(cpu, twin);
			loads += !c->slot || twin->slot;
		}
		if (turn) break;
		twin->ran = 2 * program_worth(c) + 1;
		program_open(cpu, twin);
		c->ran = c->lately = 0;
	}
	release_all();
	free(twin);
	good &= !differ && !loads;
	printf("two programs take turns: %s, %u differ, %u swaps with equal work, the one that works comes in after %u and %u instructions, at most %d\n", good ? "ok" : "wrong", differ, loads, soon[0], soon[1], SOON);
	return !good;
}

static int room_for_unrun_program(const Result* want) {
	enum { BLIND = 1 << 20, TICKS = 3 };
	DosProgram* c = programs;
	while (!strstr(c->path, "glue")) c = c->next;
	DosProgram* const twin = room_twin_of_program(c);
	c->ran = c->lately = c->native_steps = c->missed_steps = 0;
	u32 differ = 0, lost = 0, asks = 0;
	for (; !c->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	const bool came = c->slot;
	if (came) {
		ProgramSlot* const s = c->slot;
		u8* const crc = (u8*)s->file.crc;
		for (u32 i = 0; i < 4 * s->file.head.nfunction; i++) crc[i] ^= 0xff;
		memset(s->accepted, 0, s->file.head.nfunction);
		program_proofs_forget(s, 0, s->file.head.nfunction, true);
		program_rows_drop();
		program_places++;
	}
	for (const u32 from = (u32)cpu->cycle; (u32)cpu->cycle - from < BLIND;) {
		const Result r = run_program(SLICE, -1);
		differ += !same(&r, want);
	}
	const bool held = c->slot, blind = c->missed_steps > 8 * c->native_steps;
	twin->ran = 2 * program_worth(c) + twin->reload_price + 1;
	program_open(cpu, twin);
	for (asks = 0; !twin->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	c->ran = c->lately = 0;
	for (const u32 from = (u32)cpu->cycle; (u32)cpu->cycle - from < TICKS * PROGRAM_LATELY;) {
		const Result r = run_program(SLICE, -1);
		differ += !same(&r, want);
		lost += !twin->slot;
		twin->ran += r.interpreted / 2;
	}
	twin->ran = twin->lately = 0;
	for (asks = 0; !c->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	const bool back = c->slot;
	twin->ran = program_worth(c) + program_worth(c) / 4 + twin->reload_price;
	program_open(cpu, twin);
	const bool unpaid = twin->reload_price && !program_loading;
	twin->ran = 2 * program_worth(c) + twin->reload_price + 1;
	program_open(cpu, twin);
	for (asks = 0; !twin->slot && asks < SLICE; asks++) run_program(SLICE, -1);
	c->ran = c->lately = c->native_steps = 0;
	c->missed_steps = SLICE;
	const u32 from = (u32)cpu->cycle;
	do run_program(SLICE, -1), twin->ran = SLICE, twin->lately = 0;
	while (!c->slot && (u32)cpu->cycle - from < PROGRAM_LATELY);
	const bool brief = c->slot;
	c->ran = c->lately = c->native_steps = c->missed_steps = 0;
	release_all();
	free(twin);
	const bool good = came && held && blind && !differ && !lost && back && unpaid && brief;
	printf("a program that cannot run its code beside a busy one: %s, %u differ, the busy one was missing %u times, the other one %s when it stops, one that was loaded only briefly %s, one that did not run its price %s\n", good ? "ok" : "wrong", differ, lost, back ? "comes back" : "stays out", brief ? "comes in" : "stays out", unpaid ? "stays out" : "comes in");
	return !good;
}
