static int more_proofs_than_fit(void) {
	enum { FUNCTIONS = 4096, STEPS = 100000, ROW = 0x12345 };
	static ProgramSlot slot;
	static u8 accepted[FUNCTIONS], want[FUNCTIONS];
	static ProgramProof proof[FUNCTIONS];
	slot.file.head.nfunction = FUNCTIONS;
	slot.accepted = accepted;
	slot.proof = proof;
	u32 seed = 0x2545f491, wrong = 0, lost = 0, most = 0, all = 0, open = 0;
	const u32 row = program_rows.row[0];
	program_rows.row[0] = ROW;
	for (int i = 0; i < STEPS; i++) {
		seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
		const u32 f = seed % FUNCTIONS;
		ProgramProof* const p = program_proof_find_or_evict(&slot, f);
		p->first = 1 + f, p->last = f;
		accepted[f] = want[f] = seed >> 31;
		wrong += p->function != f || program_proof(&slot, f) != p;
		if (i % 1000) continue;
		u32 held = 0, use = 0;
		for (u32 k = 0; k < FUNCTIONS; k++) {
			const ProgramProof* const q = program_proof(&slot, k);
			held += q != NULL;
			use += accepted[k];
			lost += accepted[k] != want[k];
			wrong += q && q->first != 1 + k;
			u32 n = 0;
			while (!q && n < slot.nevicted && (k < slot.evicted[n].from || k > slot.evicted[n].to)) n++;
			open += accepted[k] && !q && n == slot.nevicted;
		}
		if (held > most) most = held;
		if (use > all) all = use;
	}
	const bool kept = program_rows.row[0] == ROW;
	program_rows.row[0] = row;
	const u32 room = program_proof_count(&slot);
	const bool good = !wrong && !lost && !open && kept && slot.evict_turn && most <= room && all > room;
	printf("more proofs than fit: %s, %u wrong, %u accepted functions share %u places, %u places given up, %u functions lost, %u open to stores, jumps %s\n", good ? "ok" : "wrong", wrong, all, room, slot.evict_turn, lost, open, kept ? "kept" : "wiped");
	return !good;
}

enum { WINDOW_STEP = 64, WINDOWS = 0xa0000 / WINDOW_STEP };
static struct {
	u32 from, to;
} store_window[2][WINDOWS];

static void store_windows(int turn) {
	enum { WORD = BARTFILE_STORE_TO / 4 };
	static AotState s;
	const u32 to = program_word[WORD];
	for (u32 i = 0; i < WINDOWS; i++) {
		s.ram_end = 0xa0000 - 3;
		s.base[SEG_SS] = i * WINDOW_STEP;
		program_room_known = false;
		program_store_window(&s);
		store_window[turn][i].from = s.store_from;
		store_window[turn][i].to = program_word[WORD];
	}
	program_room_known = false;
	program_word[WORD] = to;
}

static u32 windows_changed(const u8* code) {
	static u32 below[0xa000 + 1];
	u32 bad = 0;
	for (u32 i = 0; i < 0xa000; i++) below[i + 1] = below[i] + code[i];
	for (u32 i = 0; i < WINDOWS; i++) {
		const u32 at = i * WINDOW_STEP, was = store_window[0][i].from, end = store_window[0][i].to, from = store_window[1][i].from, to = store_window[1][i].to;
		if (was <= at && at < end) bad += from != was || to != end;
		else bad += from < to && below[(to + 2) / 16 + 1] != below[from / 16];
	}
	return bad;
}

static int rewritten_after_a_drop(const Result* want) {
	u32 differ = 0, dropped = 0, window = 0, reads = 0;
	for (int i = 0; i <= PATCHES; i++) {
		for (int k = 0; k < HELD; k++) run_program(SLICE, -1);
		static u8 code[0xa000];
		memset(code, 0, sizeof code);
		if (!i) store_windows(0);
		for (ProgramSlot* s = program_slot; s < program_slot + PROGRAM_SLOTS; s++)
			for (ProgramProof* p = s->proof; s->owner && p && p < s->proof + program_proof_count(s); p++) {
				if (!s->accepted[p->function] || !p->first) continue;
				for (u32 at = (s->origin >> 4) + p->first - 1; !program_system(s->file.dos.kind) && at <= (s->origin >> 4) + p->last && at < 0xa000; at++) code[at] = 1;
				program_evicted_range_add(s, p->function);
				*p = (ProgramProof){0};
				s->evict_turn++;
				dropped++;
			}
		const u32 read = ranges_read;
		if (!i) store_windows(1), window = windows_changed(code);
		reads += ranges_read - read;
		const Result r = run_patched(i);
		differ += !same(&r, &want[i]);
	}
	const bool good = !differ && dropped && !window && !reads;
	printf("code rewritten after its proof was dropped: %s, %u of %d runs differ, %u proofs dropped, %u ranges read for a store window, %u windows wrong\n", good ? "ok" : "wrong", differ, PATCHES + 1, dropped, reads, window);
	return !good;
}
