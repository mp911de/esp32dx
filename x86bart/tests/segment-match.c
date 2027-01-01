enum { NEIGHBOUR_OBJECTS = 3, NEIGHBOUR_SMALL = 0x40, NEIGHBOUR_LARGE = 0x100, NEIGHBOUR_PLACE = 0x20000, NEIGHBOUR_IP = 0x20 };

static const u32 neighbour_size[NEIGHBOUR_OBJECTS] = {NEIGHBOUR_SMALL, NEIGHBOUR_SMALL, NEIGHBOUR_LARGE};

static const u8 neighbour_bytes[NEIGHBOUR_OBJECTS][NEIGHBOUR_LARGE] = {
	{0xb8, 0, 0, 0, 0, 0xb8, 0, 0, 0, 0, 0xe8, 0x11, 0, 0, 0, 0xe8, 0x1c, 0, 0, 0, 0xc3, [0x20] = 0x31, 0xc0, 0x40, 0x40, 0x40, 0x40, 0xc3, [0x30] = 0x31, 0xdb, 0x43, 0x43, 0x43, 0x43, 0xc3},
	{0x31, 0xc9, 0x41, 0x41, 0x41, 0xe8, 0x16, 0, 0, 0, 0xc3, [0x20] = 0x31, 0xd2, 0x42, 0x42, 0x42, 0x42, 0xc3},
	{0xe8, 0x3b, 0, 0, 0, 0xe8, 0x40, 0, 0, 0, 0xe8, 0x4b, 0, 0, 0, 0xe8, 0x5a, 0, 0, 0, 0xe8, 0x6b, 0, 0, 0, 0xe8, 0x82, 0, 0, 0, 0xe8, 0x8d, 0, 0, 0, 0xe8, 0x98, 0, 0, 0, 0xe8, 0xa3, 0, 0, 0, 0xc3, [0xa0] = 0x31, 0xf6, 0x46, 0x46, 0x46, 0x46, 0xc3, [0xb0] = 0x31, 0xff, 0x47, 0x47, 0x47, 0x47, 0xc3, [0xc0] = 0x31, 0xed, 0x45, 0x45, 0x45, 0x45, 0xc3, [0xd0] = 0x31, 0xc0, 0x48, 0x48, 0x48, 0x48, 0xc3},
};

static void neighbour_write(void) {
	static u8 page[NEIGHBOUR_OBJECTS][4096];
	static const u8 record[][7] = {{7, 0, 1, 0, 2, 0, 0}, {7, 0, 6, 0, 3, 0, 0}};
	struct {
		LeHeader header;
		LeObject object[NEIGHBOUR_OBJECTS];
		u8 page_map[NEIGHBOUR_OBJECTS][4];
		u32 fixup_page[NEIGHBOUR_OBJECTS + 1];
		u8 record[sizeof record], end[2];
	} start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = NEIGHBOUR_OBJECTS,
				.start_and_stack = {1, 0, 1, NEIGHBOUR_SMALL},
				.page_size = sizeof *page,
				.last_page_size = NEIGHBOUR_LARGE,
				.object_table_at = offsetof(typeof(start), object),
				.objects = NEIGHBOUR_OBJECTS,
				.page_map_at = offsetof(typeof(start), page_map),
				.fixup_pages_at = offsetof(typeof(start), fixup_page),
				.fixup_records_at = offsetof(typeof(start), record),
				.pages_at = sizeof start,
			},
		.page_map = {{0, 0, 1, 0}, {0, 0, 2, 0}, {0, 0, 3, 0}},
		.fixup_page = {0, sizeof record, sizeof record, sizeof record},
	};
	memcpy(start.record, record, sizeof record);
	for (u32 i = 0; i < NEIGHBOUR_OBJECTS; i++) {
		start.object[i] = (LeObject){.size = neighbour_size[i], .base = (i + 1) << 16, .flags = LE_READABLE | LE_32BIT | LE_EXECUTABLE, .first_page = i + 1, .pages = 1};
		memcpy(page[i], neighbour_bytes[i], neighbour_size[i]);
	}
	add_bytes("beside.386", &start, sizeof start);
	add_bytes("beside.386", page, 2 * sizeof *page + NEIGHBOUR_LARGE);
}

static void neighbour_search_hangs(int signal) {
	static const char text[] = "neighbours of an object: wrong, the search does not end\n";
	(void)signal;
	_exit(write(1, text, sizeof text - 1) > 0 ? 1 : 2);
}

static int neighbour_check(char** argv) {
	static const struct Case flat = {"neighbours", "beside.386", .flat = true};
	static const struct {
		const char* name;
		bool left, large;
	} memories[] = {{"still empty memory", false, false}, {"what is left of a larger one", true, false}, {"the larger one in its place", false, true}};
	int bad = 0;
	the = &flat;
	enter_work();
	neighbour_write();
	run(0, (char*[]){argv[1], "--format", "le", "beside.386", NULL});
	run(0, (char*[]){argv[2], "beside.386.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "beside.386.cle", "p.ir", "-o", "beside.bart", NULL});
	signal(SIGALRM, neighbour_search_hangs);
	for (u32 i = 0; i < sizeof memories / sizeof *memories; i++) {
		const u32 small = NEIGHBOUR_PLACE + NEIGHBOUR_SMALL, large = small + NEIGHBOUR_SMALL;
		new_cpu();
		protect();
		for (int k = 0; k < 6; k++) set_seg(cpu, k, k == SEG_CS ? CODE : DATA);
		cpu->flags = 2;
		find_programs();
		memset(memory + NEIGHBOUR_PLACE, 0, 4096);
		memcpy(memory + NEIGHBOUR_PLACE, neighbour_bytes[0], NEIGHBOUR_SMALL);
		if (memories[i].left) memcpy(memory + small, neighbour_bytes[2], NEIGHBOUR_LARGE);
		memcpy(memory + small, neighbour_bytes[1], NEIGHBOUR_SMALL);
		if (memories[i].large) memcpy(memory + large, neighbour_bytes[2], NEIGHBOUR_LARGE);
		AOT_M32(memory + NEIGHBOUR_PLACE + 1) = small;
		AOT_M32(memory + NEIGHBOUR_PLACE + 6) = large;
		alarm(3);
		for (int n = 0; n < TWO_WARM; n++) {
			cpu->next_ip = NEIGHBOUR_PLACE + NEIGHBOUR_IP;
			cpui386_step(cpu, 2);
			cpu->cycle += PROGRAM_WAIT;
		}
		alarm(0);
		const ProgramPlace* const place = programs && programs->slot ? programs->slot->place : NULL;
		const bool good = place && place[0].placed && place[1].placed && place[1].origin + place[1].start == small && place[2].placed == memories[i].large && (!place[2].placed || place[2].origin + place[2].start == large);
		printf("neighbours of an object beside %s: %s, placed %d %d %d\n", memories[i].name, good ? "ok" : "wrong", place && place[0].placed, place && place[1].placed, place && place[2].placed);
		bad += !good;
		release_all();
	}
	return bad;
}

static u32 segment_owner_ask(u32 clocks, bool* runs) {
	const u32 before = bart_checks;
	cpu->cycle += clocks;
	set_seg(cpu, SEG_CS, WINDOWS_CODE);
	cpu->next_ip = 0;
	*runs = program_by_selector(cpu);
	return bart_checks - before;
}

static int segment_owner_is_remembered(char** argv) {
	enum { TIMES = 12, ELSEWHERE = 0x4000, LATER = PROGRAM_AGAIN + 2 };
	the = &shortened;
	enter_work();
	write_shortened(WINDOWS_SIZE);
	run(0, (char*[]){argv[1], (char*)the->file, "-o", "p.cle", NULL});
	run(0, (char*[]){argv[2], "p.cle", "-o", "p.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "p.cle", "p.ir", "-o", "glue.bart", NULL});
	new_cpu();
	protect();
	find_programs();
	DosProgram* c = programs;
	const ProgramSelector* const k = program_selector_of(WINDOWS_CODE, false);
	bool runs, ran = false;
	u32 empty = 0, waiting = 0;
	memset(memory + the->base, 0, the->size);
	segment_owner_ask(0, &runs);
	for (int i = 0; i < TIMES; i++) empty += segment_owner_ask(2 * PROGRAM_AGAIN / 3, &runs), ran |= runs;
	memcpy(memory + the->base, the->code, the->size);
	c->tried = (u32)cpu->cycle | 1;
	c->wait = 1 << 30;
	segment_owner_ask(LATER, &runs);
	ran |= runs;
	const bool filled = k->owner == c;
	for (int i = 0; i < TIMES; i++) waiting += segment_owner_ask(LATER, &runs), ran |= runs;
	memset(memory + the->base, 0, the->size);
	segment_owner_ask(LATER, &runs);
	const bool emptied = !runs && !k->owner;
	memcpy(memory + the->base, the->code, the->size);
	c->tried = 0;
	segment_owner_ask(LATER, &runs);
	for (int i = 0; i < LEAVE_WARM; i++) run_program(SLICE, -1);
	c = programs;
	segment_owner_ask(PROGRAM_WAIT, &runs);
	const bool loaded = runs && k->slot == c->slot;
	memcpy(memory + the->base + ELSEWHERE, the->code, the->size);
	memset(memory + the->base, 0, the->size);
	descriptor(WINDOWS_CODE & ~7, ((the->base + ELSEWHERE) & 0xffff) << 16 | (WINDOWS_SIZE - 1), (the->base + ELSEWHERE) >> 16 | 0xfb00);
	segment_owner_ask(0, &runs);
	const bool moved = runs && program->lo == the->base + ELSEWHERE;
	program_release(c->slot);
	c->tried = (u32)cpu->cycle | 1;
	segment_owner_ask(0, &runs);
	const bool freed = !runs && k->owner == c;
	program_drop(c);
	segment_owner_ask(LATER, &runs);
	const bool gone = !runs && !k->owner && !programs;
	const bool good = !ran && !empty && filled && waiting == TIMES && emptied && loaded && moved && freed && gone;
	printf("a segment whose owner is remembered: %s, %u checks while empty, %u for %d asks while it waits, filled %d, emptied %d, loaded %d, moved %d, freed %d, file gone %d\n", good ? "ok" : "wrong", empty, waiting, TIMES, filled, emptied, loaded, moved, freed, gone);
	return !good;
}

static int sign_of_zeros_is_ignored(char** argv) {
	enum { AFTER = 0x240, SIZE = 0x243 };
	static const u8 start[] = {0xe8, 0xfd, 0x01, 0xe8, 0x3a, 0x02, 0xc3}, after[] = {0x31, 0xc0, 0xc3};
	u8 zeros[SIZE] = {0};
	the = &shifts;
	enter_work();
	memcpy(zeros, start, sizeof start);
	memcpy(zeros + AFTER, after, sizeof after);
	add_bytes("a.com", zeros, SIZE);
	run(0, (char*[]){argv[1], "a.com", NULL});
	run(0, (char*[]){argv[2], "a.com.cle", "-o", "a.ir", NULL});
	build_module((char*[]){argv[3], "--backend=direct", "a.com.cle", "a.ir", "-o", "a.bart", NULL});
	new_cpu();
	const Result want = run_program(SLICE, -1);
	translate_real(argv);
	const DosProgram* other = programs;
	while (other && strcmp(other->path, "./a.bart")) other = other->next;
	Result r = want;
	for (int i = 0; i < 64 && (r.interpreted || !bart_calls); i++) r = run_program(SLICE, -1);
	const bool good = other && !other->slot && !other->met && !r.interpreted && same(&r, &want);
	printf("a program beside one with a sign of zeros: %s, %u interpreted, the other one is %s\n", good ? "ok" : "wrong", r.interpreted, !other ? "not known" : other->slot ? "loaded" : other->met ? "met" : "left alone");
	return !good;
}
