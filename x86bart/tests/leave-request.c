enum { LEAVE_ANYWHERE = 1 << 30, LEAVE_WARM = 8, LEAVE_CARELESS = 5, LEAVE_RETRY = 64, LEAVE_STEPS = offsetof(AotState, steps) / 4 };

typedef struct {
	void (*on_stop)(void);
	bool stop_anywhere, irq_enabled;
	u32 deferred, steps_withheld, s10_clobbered, stop_cycle;
} TestLeaveRequest;
static TestLeaveRequest test_leave_request;

static bool test_pc_in_timer_code(u32 pc) {
	for (const ProgramSlot* p = program_slot; p < program_slot + PROGRAM_SLOTS; p++) {
		const u32 at = pc - BARTFILE_ADDRESS - p->file.at;
		if (p->owner && p->file.lent && at < p->file.head.bank) return p->file.timer_clock && at >= p->file.word[BARTFILE_CODE] && at < p->file.word[BARTFILE_ENTER];
	}
	return false;
}

static void test_leave_request_deliver(BartRv* m) {
	TestLeaveRequest* const q = &test_leave_request;
	const bool answers = test_pc_in_timer_code(m->pc), called = m->pc - PRIMARY_CALLS < 4 * BARTFILE_ABI_SLOTS;
	if (q->on_stop) q->on_stop();
	q->on_stop = NULL;
	if (!answers && !q->stop_anywhere) {
		q->deferred++;
		program_stop_hook.due_retired += LEAVE_RETRY;
		return;
	}
	program_stop_hook.due_retired = ~0ull;
	const s32 held = (s32)m->x[26], stored = (s32)primary_state[LEAVE_STEPS];
	q->stop_cycle = (u32)aot_deadline - (u32)(stored < held ? stored : held);
	q->irq_enabled = primary_state[offsetof(AotState, eflags) / 4] & IF;
	if (!answers) {
		if (!called) m->x[26] = 0;
		return;
	}
	const u32 lent = held > 0 ? (u32)held : 0;
	m->x[26] -= lent;
	primary_state[LEAVE_STEPS] -= lent;
	aot_deadline -= lent;
	q->steps_withheld += lent;
}

static void test_leave_request_end(BartRv* m) {
	TestLeaveRequest* const q = &test_leave_request;
	q->s10_clobbered += m->x[26] != PRIMARY_CALLS;
	primary_state[LEAVE_STEPS] += q->steps_withheld;
	aot_deadline += q->steps_withheld;
	q->steps_withheld = 0;
}

static void leave_raise_irq(void) { cpu->intr = true; }

static bool leave_run(bool (*one)(void), u32 at, bool careless) {
	test_leave_request = (TestLeaveRequest){.on_stop = leave_raise_irq, .stop_anywhere = careless};
	program_stop_hook.due_retired = bart_rv_retired + at;
	program_stop_hook.on_stop = test_leave_request_deliver;
	program_stop_hook.on_end = test_leave_request_end;
	const bool good = one();
	program_stop_hook.due_retired = ~0ull;
	return good;
}

static u32 leave_late_clocks(void) {
	const s32 behind = (s32)(delivered - test_leave_request.stop_cycle);
	return test_leave_request.irq_enabled && behind > 0 ? (u32)behind : 0;
}

static int leave_check_everywhere(const char* name, bool (*one)(void), u64 instructions, u32 apart) {
	u32 asked = 0, wrong = 0, refused = 0, spoiled = 0, late = 0, careless = 0, lost = 0, tried = 0;
	if (!timer_clock) return 0;
	for (int i = 0; i < LEAVE_WARM; i++) leave_run(one, 0, false);
	for (u32 at = 0; at < instructions; at += apart, asked++) {
		wrong += !leave_run(one, at, false);
		refused += test_leave_request.deferred != 0;
		spoiled += test_leave_request.s10_clobbered;
		if (leave_late_clocks() > late) late = leave_late_clocks();
	}
	for (u32 at = 0; at < instructions; at += LEAVE_CARELESS * apart, tried++) {
		const bool same_end = leave_run(one, at, true) && !test_leave_request.s10_clobbered;
		careless += !same_end;
		lost += same_end && leave_late_clocks() > late_limit;
	}
	const bool good = !wrong && !spoiled && refused && careless && late <= late_limit;
	printf("%s, asked to leave at %u RISC-V instructions in turn: %s, %u wrong, %u later because s10 was no flag, %u spoil a register of the caller, at most %u of %u clocks late, with s10 cleared anywhere %u of %u wrong and %u lost\n",
		   name, asked, good ? "ok" : "wrong", wrong, refused, spoiled, late, late_limit, careless, tried, lost);
	return !good;
}

static const Result* leave_want;

static bool leave_program_matches(void) {
	const Result r = run_program((int)leave_want->instructions, LEAVE_ANYWHERE);
	bool known = false;
	u32 last = 0;
	for (u32 i = 0; i < sizeof due / sizeof *due && !known; i++) {
		known = due[i] == r.delivered && due_ip[i] == r.saved_ip;
		if (due[i] > last) last = due[i];
	}
	return (known || r.delivered > last) && same(&r, leave_want);
}

static int leave_check_program(const Result* want) {
	const u64 before = bart_rv_retired;
	run_program((int)want->instructions, -1);
	leave_want = want;
	return leave_check_everywhere(the->name, leave_program_matches, bart_rv_retired - before, 61);
}
