enum { TEST_PAGE_ORDER_FROM = 0x120, TEST_PAGE_ORDER_TO = 0x1a0, TEST_PAGE_ORDER_LOAD = 0x130, TEST_PAGE_ORDER_STORE = 0x131, TEST_PAGE_ORDER_ENTRY = PAGES + 4 * TEST_PAGE_ORDER_LOAD, TEST_PAGE_ORDER_ELSEWHERE = 0x7f000, TEST_PAGE_ORDER_STEPS = 2200, TEST_PAGE_ORDER_WARM = 8, TEST_PAGE_ORDER_TARGET = HELD_HANDLER + 3, TEST_PAGE_ORDER_VALUE = HELD_HANDLER + 7, TEST_PAGE_ORDER_ROOT = HELD_HANDLER + 16 };

static const u8 test_page_order_bytes[HELD_SIZE] = {
	0xbe, 0x00, 0x00, 0x13, 0x00, 0xbf, 0x00, 0x10, 0x13, 0x00, 0x31, 0xc0, 0x31, 0xed, 0xb9, 0xc8, 0x00, 0x00, 0x00,
	0x03, 0x06, 0x03, 0x6f, 0x08, 0x89, 0x07, 0x33, 0x6e, 0x04, 0xff, 0x46, 0x08, 0x83, 0xc6, 0x04, 0x83, 0xc7, 0x04, 0x49, 0x75, 0xea,
	[0x29] = 0xeb, 0x3d, [HELD_FINISH] = 0xeb, 0xfe, [HELD_POINTER] = HELD_HANDLER, [HELD_HANDLER] = 0x57, 0xc7, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x0f, 0x20, 0xdf, 0x81, 0xf7, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x22, 0xdf, 0x5f, 0xcf,
};

static const struct TestPageOrderCase {
	const char *name, *file;
	u32 at, value, root;
	bool alias, fault;
} page_order_cases[] = {
	{"a page table entry that an interrupt rewrites in moved memory", "entry.386", TEST_PAGE_ORDER_ENTRY, HELD_LATER | 0x67, 0},
	{"another page directory that an interrupt loads over moved memory", "root.386", TEST_PAGE_ORDER_ELSEWHERE, 0, DIRECTORY ^ HELD_DIRECTORY},
	{"a moved page that an interrupt takes away", "gone.386", TEST_PAGE_ORDER_ENTRY, 0, 0, .fault = true},
	{"a moved page that an interrupt makes read only", "fixed.386", TEST_PAGE_ORDER_ENTRY, (TEST_PAGE_ORDER_FROM + TEST_PAGE_ORDER_TO - 1 - TEST_PAGE_ORDER_LOAD) << 12 | 0x65, 0, .fault = true},
	{"a moved page at two addresses", "twice.386", TEST_PAGE_ORDER_ELSEWHERE, 0, 0, .alias = true},
}, *page_order_case;

static u32 test_page_order_frame(u32 page) {
	if (page_order_case->alias && page == TEST_PAGE_ORDER_LOAD) page = TEST_PAGE_ORDER_STORE;
	return page - TEST_PAGE_ORDER_FROM < TEST_PAGE_ORDER_TO - TEST_PAGE_ORDER_FROM ? TEST_PAGE_ORDER_FROM + TEST_PAGE_ORDER_TO - 1 - page : page;
}

static u8* test_page_order_guest_page(u32 page) { return memory + cpui386_phys_to_host(page << 12); }

static bool test_page_order_ram_is_open(void) {
	const u32 page = TEST_PAGE_ORDER_STORE << 12;
	return bart_pages_swapped && page - program_open_ram.lo < program_open_ram.bytes && program_open_ram.at + page == (uintptr_t)test_page_order_guest_page(test_page_order_frame(TEST_PAGE_ORDER_STORE));
}

static Pages test_page_order_run(int slice, int interrupt) {
	const u32 part[] = {test_page_order_frame(TEST_PAGE_ORDER_LOAD), test_page_order_frame(TEST_PAGE_ORDER_STORE), HELD_LATER >> 12, HELD_OTHER >> 12};
	start();
	for (u32 i = 0; i < 4; i++)
		for (u32 at = 0; at < 4096; at += 4) AOT_M32(test_page_order_guest_page(part[i]) + at) = (at + 1) * 0x9e3779b9u * (part[i] + 1);
	for (u32 page = 0; page < 1024; page++) AOT_M32(memory + PAGES + page * 4) = AOT_M32(memory + HELD_PAGES + page * 4) = test_page_order_frame(page) << 12 | 0x67;
	AOT_M32(memory + HELD_PAGES + TEST_PAGE_ORDER_LOAD * 4) = HELD_OTHER | 0x67;
	AOT_M32(memory + DIRECTORY) = PAGES | 0x67;
	AOT_M32(memory + HELD_DIRECTORY) = HELD_PAGES | 0x67;
	bart_note_write(PAGES, 4096);
	cpu->cr0 |= CR0_WP;
	cpu->cr2 = 0;
	cpu->stop = CPU_RUNNING;
	cpu->cr3 = DIRECTORY;
	tlb_clear(cpu);
	const unsigned long from = (unsigned long)cpu->cycle;
	const u64 before = insns_interp, built = bart_rv_retired;
	Pages r = {0};
	bool finished = false;
	for (int i = 0; i < 2 * TEST_PAGE_ORDER_STEPS && !finished; i++) {
		const int left = interrupt - (int)((unsigned long)cpu->cycle - from);
		if (interrupt >= 0 && left <= 0 && saved_ip < 0) {
			r.raised = (u32)((unsigned long)cpu->cycle - from);
			cpu->intr = true;
		}
		page_order.rest = 0;
		cpui386_step(cpu, left > 0 && left < slice ? left : slice);
		finished = cpu->stop == CPU_HALTED || (cpu->next_ip == the->finish && (interrupt < 0 || saved_ip >= 0));
	}
	if (cpu->shutdown || !finished) fail("%s: the program stops at %x", the->name, cpu->ip);
	if (cpu->stop == CPU_HALTED) memcpy(r.frame, memory + cpu->gprx[4].r32, sizeof r.frame);
	r.frame[3] &= ~AF;
	r.entry = cle_crc32(0, memory + PAGES, 4096);
	r.cr2 = cpu->cr2;
	r.cr3 = cpu->cr3;
	refresh_flags(cpu);
	for (int i = 0; i < 8; i++) r.r[i] = cpu->gprx[i].r32;
	r.flags = cpu->flags & ~AF;
	for (u32 i = 0; i < 4; i++) r.memory = cle_crc32(r.memory, test_page_order_guest_page(part[i]), 4096);
	r.instructions = (u32)((unsigned long)cpu->cycle - from);
	r.interpreted = (u32)(insns_interp - before);
	if (saved_ip >= 0) r.delivered = delivered - (u32)from;
	r.built = bart_rv_retired - built;
	return r;
}

static Pages test_page_order_want[TEST_PAGE_ORDER_STEPS];

static bool leave_page_order_matches(void) {
	const Pages r = test_page_order_run(TEST_PAGE_ORDER_STEPS, LEAVE_ANYWHERE);
	u32 last = 0;
	for (int i = 0; i < TEST_PAGE_ORDER_STEPS; i++) {
		if (test_page_order_want[i].instructions && test_page_order_want[i].delivered == r.delivered) return !memcmp(&r, &test_page_order_want[i], offsetof(Pages, delivered));
		if (test_page_order_want[i].delivered > last) last = test_page_order_want[i].delivered;
	}
	return r.delivered > last;
}

static int test_page_order_check(char** argv, const struct TestPageOrderCase* with) {
	static u8 code[HELD_SIZE];
	static struct Case one;
	page_order_case = with;
	memcpy(code, test_page_order_bytes, HELD_SIZE);
	AOT_M32(code + TEST_PAGE_ORDER_TARGET) = with->at;
	AOT_M32(code + TEST_PAGE_ORDER_VALUE) = with->value;
	AOT_M32(code + TEST_PAGE_ORDER_ROOT) = with->root;
	one = holding;
	one.name = with->name;
	one.file = with->file;
	one.code = code;
	the = &one;
	enter_work();
	prepare_held();
	const Pages plain = test_page_order_run(1, -1);
	int last = 0, other = 0, faults = 0;
	for (u32 at = 0; at < TEST_PAGE_ORDER_STEPS; at++) {
		const Pages r = test_page_order_run(TEST_PAGE_ORDER_STEPS, (int)at);
		if (r.raised >= plain.instructions - HELD_WARM) break;
		test_page_order_want[r.raised] = r;
		last = (int)r.raised;
		other += r.memory != plain.memory || memcmp(r.r, plain.r, sizeof r.r);
		faults += r.cr2 != 0;
	}
	if (bart_calls) fail("the reference runs translated");
	translate_flat(argv);
	Pages now;
	for (int i = 0; i < 64 && !bart_calls; i++) test_page_order_run(TEST_PAGE_ORDER_STEPS, -1);
	for (int i = 0; i < TEST_PAGE_ORDER_WARM; i++) now = test_page_order_run((int)plain.instructions, -1);
	bool open = test_page_order_ram_is_open();
	int slices = 0, interrupts = 0, unknown = 0, second = 0;
	for (int slice = 1; slice <= HELD_LONGEST; slice++) {
		const Pages r = test_page_order_run(slice, -1);
		slices += memcmp(&r, &plain, offsetof(Pages, raised)) != 0;
	}
	for (int at = 1; at < last; at++) {
		const Pages r = test_page_order_run(TEST_PAGE_ORDER_STEPS, at);
		note_lateness(r.raised, at);
		if (r.raised > (u32)last) continue;
		unknown += !test_page_order_want[r.raised].instructions;
		interrupts += memcmp(&r, &test_page_order_want[r.raised], offsetof(Pages, raised)) != 0;
	}
	const int asked = leave_check_everywhere(the->name, leave_page_order_matches, now.built, 23);
	for (u32 page = TEST_PAGE_ORDER_FROM; page < TEST_PAGE_ORDER_TO; page++) memset(test_page_order_guest_page(page), (int)page, 4096);
	cpui386_reset(cpu);
	for (u32 page = TEST_PAGE_ORDER_FROM; page < TEST_PAGE_ORDER_TO; page++)
		for (u32 at = 0; at < 4096; at++) second += memory[(page << 12) + at] != (u8)page;
	protect();
	for (int i = 0; i < TEST_PAGE_ORDER_WARM; i++) now = test_page_order_run((int)plain.instructions, -1);
	second += memcmp(&now, &plain, offsetof(Pages, raised)) != 0;
	open &= test_page_order_ram_is_open();
	const bool right = open && !slices && !interrupts && !unknown && !second && last && (other || with->alias) && !with->fault == !faults && latest <= late_limit;
	printf("%s: %s, memory %s, %d of %d slices differ, %d of %d interrupts differ, %d unknown, %d of them change the result, %d fault, %d wrong after a reset, at most %u of %u clocks late\n", the->name, right ? "ok" : "wrong", open ? "in place" : "not in place", slices, HELD_LONGEST, interrupts, last, unknown, other, faults, second, latest, late_limit);
	return !right || asked;
}
