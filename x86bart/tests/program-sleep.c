static bool sleep_after_idling(ProgramSlot* s) {
	cpu->cycle += 2 * PROGRAM_SLEEP;
	program_check(cpu);
	return s->owner && !s->awake;
}

static void sleep_clear_store_debt(ProgramSlot* s) {
	program_written(cpu);
	program_besides_share();
	s->code_stored_into = false;
	s->beside_stores = s->beside_stores_paid = 0;
}

static int sleep_until_stored_into(const Result* want) {
	ProgramSlot* s = program_slot;
	for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
	while (s < program_slot + PROGRAM_SLOTS && !(s->awake && s->lo == the->base)) s++;
	if (s == program_slot + PROGRAM_SLOTS) return 0;
	sleep_clear_store_debt(s);
	const bool wiped = sleep_after_idling(s);
	const u32 before = bart_checks;
	Result r = run_program(SLICE, -1);
	const u32 checks = bart_checks - before;
	bool right = same(&r, &want[0]);
	sleep_clear_store_debt(s);
	cpu->cycle += 2 * PROGRAM_SLEEP;
	r = run_patched(1);
	right &= same(&r, &want[1]);
	const bool slept = sleep_after_idling(s);
	r = run_program(SLICE, -1);
	right &= same(&r, &want[0]);
	const bool good = !wiped && !checks && right && slept;
	printf("a program that idles: %s, %s, %u checks when it runs again, %s after a store into it, results %s\n", good ? "ok" : "wrong", wiped ? "wiped" : "kept", checks, slept ? "asleep" : "awake", right ? "right" : "wrong");
	return !good;
}

static u32 sleep_gap_beside_code(const ProgramSlot* s) {
	for (u32 at = s->lo; at < s->lo + s->n; at++)
		if (bart_page_is_watched(at) && !program_covered(cpu, at, at + 1)) return at;
	return 0;
}

static u32 sleep_count_stores(ProgramSlot* s, u32 at, u32 most) {
	for (u32 n = 0; n < most; n++) {
		bart_note_write(at, 1);
		program_written(cpu);
		if (sleep_after_idling(s)) return n + 1;
	}
	return most;
}

static int sleep_while_stored_beside(const Result* want) {
	enum { MOST = 4096 };
	ProgramSlot* s = program_slot;
	for (int i = 0; i < HELD; i++) run_program(SLICE, -1);
	while (s < program_slot + PROGRAM_SLOTS && !(s->awake && s->lo == the->base)) s++;
	if (s == program_slot + PROGRAM_SLOTS) return 0;
	u32 stores[2], price[2];
	bool right = true;
	sleep_clear_store_debt(s);
	for (int i = 0; i < 2; i++) {
		const u32 at = sleep_gap_beside_code(s);
		program_besides_share();
		price[i] = s->proven_functions + s->beside_stores_paid;
		stores[i] = s->beside_stores;
		stores[i] += at ? sleep_count_stores(s, at, MOST) : 0;
		const Result r = run_program(SLICE, -1);
		right &= same(&r, &want[0]);
	}
	const bool good = stores[0] == price[0] + 1 && stores[1] == price[1] + 1 && price[1] > price[0] && right;
	printf("stores beside the code of a program that idles: %s, asleep after %u at a price of %u, then after %u at %u, results %s\n", good ? "ok" : "wrong", stores[0], price[0], stores[1], price[1], right ? "right" : "wrong");
	return !good;
}
