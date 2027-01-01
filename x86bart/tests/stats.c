#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <stdio.h>

#include "fast/fast.c"

enum { HOT = 16, COLD = 4000, EVENTS = 60000, PANEL_ROOM = 8192 - 32 };

static int wrong;

static void expect(bool good, const char* what) {
	if (!good) {
		printf("wrong: %s\n", what);
		wrong++;
	}
}

static u32 set_of(u32 at) { return (at * 0x9E3779B1u) >> 26; }

static u32 same_set(u32 set, u32 nth) {
	for (u32 at = 0x1000;; at++)
		if (set_of(at) == set && !nth--) return at;
}

static void a_full_set_evicts_its_smallest(void) {
	static BartLive l;
	u32 at[5];
	memset(&l, 0, sizeof l);
	for (u32 i = 0; i < 5; i++) at[i] = same_set(9, i);
	for (u32 i = 0; i < 4; i++)
		for (u32 k = 0; k < 10 * (i + 1) - (i == 2 ? 27 : 0); k++) bart_exit(&l, at[i], BART_EXIT_NO_ENTRY, i, 0, 0);
	bart_exit(&l, at[4], BART_EXIT_REFUSED_PORT, 7, 0, 0);
	const BartSite* set = &l.site[9 * BART_SITE_WAYS];
	u32 kept = 0, fresh = 0;
	for (u32 i = 0; i < BART_SITE_WAYS; i++) {
		kept += set[i].at == at[0] && set[i].count == 10 && !set[i].inherited;
		kept += set[i].at == at[1] && set[i].count == 20;
		kept += set[i].at == at[3] && set[i].count == 40;
		fresh += set[i].at == at[4] && set[i].count == 4 && set[i].inherited == 3 && set[i].reason == BART_EXIT_REFUSED_PORT && set[i].owner == 7;
		expect(set[i].at != at[2], "the entry with the smallest count left the set");
	}
	expect(kept == 3, "the three larger entries stay with their counts");
	expect(fresh == 1, "the newcomer inherits the smallest count and stores it");
	expect(l.reason[BART_EXIT_NO_ENTRY] == 73 && l.reason[BART_EXIT_REFUSED_PORT] == 1, "each exit counts under its reason");
}

static void the_hot_sites_survive(void) {
	static BartLive l;
	static u32 truth[HOT + COLD];
	static BartSite top[BART_TOP];
	u32 seed = 12345;
	memset(&l, 0, sizeof l);
	for (u32 i = 0; i < EVENTS; i++) {
		seed = seed * 1664525u + 1013904223u;
		const u32 pick = seed >> 8, site = pick % 100 < 80 ? pick / 100 % HOT : HOT + pick / 100 % COLD;
		truth[site]++;
		bart_exit(&l, 0x100000 + site * 37, site % BART_EXIT_KINDS, site & 15, 0, 0);
	}
	const u32 n = bart_sites_top(l.site, top, BART_TOP);
	expect(n == BART_TOP, "the list of top sites is full");
	for (u32 i = 1; i < n; i++) expect(top[i - 1].count >= top[i].count, "the top sites come in order of their count");
	for (u32 site = 0; site < HOT; site++) {
		u32 i = 0;
		while (i < HOT && top[i].at != 0x100000 + site * 37) i++;
		expect(i < HOT, "a hot site is among the first sixteen");
		if (i == HOT) continue;
		expect(top[i].count >= truth[site] && top[i].count - top[i].inherited <= truth[site], "the true count lies between count less inherited and count");
		expect(top[i].inherited * 1000ull <= truth[site] * 55ull, "the possible error of a hot site is at most 5.5%");
	}
}

static void interpreted_clocks_go_to_the_reason_before(void) {
	static BartLive l;
	memset(&l, 0, sizeof l);
	bart_exit(&l, 0x2000, BART_EXIT_V86, 0, 100, 40);
	bart_exit(&l, 0x3000, BART_EXIT_REFUSED_INT, 0, 400, 90);
	bart_exit_work(&l, 1000, 90);
	expect(l.work[BART_EXIT_V86] == 250, "the clocks after an exit, less the translated ones, count for its reason");
	expect(l.work[BART_EXIT_REFUSED_INT] == 600, "the open stretch counts when it is closed");
	u32 others = 0;
	for (int i = 0; i < BART_EXIT_KINDS; i++) others += i != BART_EXIT_V86 && i != BART_EXIT_REFUSED_INT ? l.work[i] : 0;
	expect(!others, "no clock counts before the first exit");
}

static BartPublished shared;
static atomic_bool done;

static void* publisher(void* unused) {
	for (uint64_t v = 1; !atomic_load(&done); v++) {
		BartCopy* c = bart_publish_begin(&shared);
		const uint64_t wide = v << 32 | (v & 0xffffffffu);
		c->translated = c->interpreted = c->entries = c->exits = wide;
		for (int i = 0; i < BART_EXIT_KINDS; i++) c->reason[i] = c->work[i] = wide;
		for (int i = 0; i < BART_PROGRAMS; i++) c->program[i].instructions = wide;
		bart_publish_end(&shared);
	}
	return NULL;
}

static void a_reader_never_sees_a_torn_copy(void) {
	static BartCopy c;
	pthread_t thread;
	u32 reads = 0, torn = 0;
	assert(!pthread_create(&thread, NULL, publisher, NULL));
	for (u32 i = 0; i < 2000000 && reads < 20000; i++) {
		if (!bart_copy_read(&shared, &c)) continue;
		reads++;
		const uint64_t wide = c.translated;
		bool same = c.interpreted == wide && c.entries == wide && c.exits == wide && (wide >> 32) == (wide & 0xffffffffu);
		for (int k = 0; k < BART_EXIT_KINDS; k++) same &= c.reason[k] == wide && c.work[k] == wide;
		for (int k = 0; k < BART_PROGRAMS; k++) same &= c.program[k].instructions == wide;
		torn += !same;
	}
	atomic_store(&done, true);
	pthread_join(thread, NULL);
	expect(reads >= 100, "the reader gets copies while the publisher writes");
	expect(!torn, "no copy mixes two publications");
}

static DosProgram* program_of(const char* path, u32 functions, u32 code, unsigned long long retired) {
	static u8 index;
	DosProgram* c = calloc(1, sizeof *c);
	snprintf(c->path, sizeof c->path, "%s", path);
	c->nfunction = functions;
	c->code = code;
	c->retired = retired;
	c->head.crc = 0x1234abcd;
	c->head.program = 0x0badf00d;
	c->index = index++;
	c->ran = 700 + functions;
	c->lately = 900;
	c->reload_price = 5;
	c->next = programs;
	return programs = c;
}

static const BartProgram* named(const BartCopy* c, const char* name) {
	for (u32 i = 0; i < c->programs; i++)
		if (!strcmp(c->program[i].name, name)) return &c->program[i];
	return NULL;
}

static bool balanced(const char* json) {
	int depth = 0;
	bool text = false;
	for (; *json; json++) {
		if (*json == '"') text = !text;
		if (text) continue;
		depth += (*json == '{' || *json == '[') - (*json == '}' || *json == ']');
		if (depth < 0) return false;
	}
	return !depth && !text;
}

static void the_published_copy(CPUI386* cpu) {
	static BartCopy c, again;
	static char json[BART_JSON_BYTES], panel[PANEL_ROOM];
	static CPUI386 before;
	DosProgram* wolf = program_of("/sdcard/bart/cache/WOLF3D.EXE.bart", 412, 90000, 5000000000ull);
	DosProgram* idle = program_of("./KERNEL.SYS.bart", 30, 7000, 0);
	wolf->slot = &program_slot[0];
	program_slot[0].owner = wolf;
	cpu->cycle = 1000;
	bart_calls = 0xfffffff0u;
	bart_publish(cpu, 2000000, 0);
	bart_calls += 0x20;
	bart_single += 3;
	bart_outside += 4;
	bart_changed += 5;
	bart_checks += 6;
	bart_flips += 7;
	aot_smc_exits += 8;
	aot_map_checks += 9;
	aot_map_bad += 2;
	bart.live.native += 0xf0000000u;
	bart.live.interpreted += 1000;
	bart.live.refused = 2;
	bart.live.deadlines = 11;
	bart.live.lookups = 12;
	bart.live.video = 13;
	bart.live.linear_clears = 14;
	bart.live.unloads = 1;
	bart.live.read_bytes = 4096;
	bart.live.load_us = 777;
	bart_count_irq(0, 1);
	bart_count_irq(12, 1 | 4 | 0x1000);
	bart_exit(&bart.live, 0xf1234, BART_EXIT_REFUSED_PORT, wolf->index, 1000, bart.live.native);
	bart_exit(&bart.live, 0xf1234, BART_EXIT_REFUSED_PORT, wolf->index, 1000, bart.live.native);
	bart_exit(&bart.live, 0x777, BART_EXIT_INTERRUPT, BART_NO_OWNER, 1000, bart.live.native);
	cpu->cycle = 1600;
	bart_publish(cpu, 3000000, 0);
	bart.live.native += 0x20000000u;
	bart_publish(cpu, 4000000, 0);
	expect(bart_stats_read(&c), "a reader gets the published copy");
	expect(c.uptime_ms == 4000 && !c.since_ms && !c.clears, "the copy carries its time");
	expect(c.entries == 0x100000010ull && c.inside == 3 && c.outside == 4 && c.changed == 5 && c.checks == 6 && c.page_flips == 7, "32-bit counters add up across their wrap");
	expect(c.overwritten == 8 && c.maps == 9 && c.maps_refused == 2, "the map and overwrite counters are in the copy");
	expect(c.translated == 0x110000000ull && c.interpreted == 1000, "the clocks grow past 32 bits");
	expect(c.deadlines == 11 && c.lookups == 12 && c.video == 13 && c.linear_clears == 14 && c.unloads == 1 && c.read_bytes == 4096 && c.load_us == 777, "the slow paths and the loader are in the copy");
	expect(c.irq[0] == 1 && c.irq[12] == 1 && c.depth == 2, "interrupts count for their line, with the deepest nesting");
	expect(c.exits == 3 && c.reason[BART_EXIT_REFUSED_PORT] == 2 && c.reason[BART_EXIT_INTERRUPT] == 1, "exits count by reason");
	expect(c.work[BART_EXIT_INTERRUPT] == 600, "the interpreted clocks of the open stretch are published");
	expect(c.found == 2 && c.loaded == 1 && c.refused == 2 && c.programs == 2, "the programs are counted");
	expect(!strcmp(c.program[0].name, "WOLF3D.EXE") && c.program[0].functions == 412 && c.program[0].code == 90000 && c.program[0].loaded && c.program[0].instructions == 5000000000ull, "the busiest program is first, with its facts");
	expect(c.program[0].crc == 0x1234abcd && c.program[0].program_crc == 0x0badf00d, "a program carries the sums of its header");
	expect(named(&c, "KERNEL.SYS") && !named(&c, "KERNEL.SYS")->loaded, "a program that is not loaded is listed");
	expect(c.sites == 2 && c.site[0].at == 0xf1234 && c.site[0].count == 2 && c.site[0].owner == 0 && c.site[1].owner == BART_NO_OWNER, "the top sites name their program by its place in the list");

	expect(bart_stats_json(&c, "0.1.0", json, sizeof json) && balanced(json), "the JSON is complete");
	expect(strstr(json, "{\"uptime_ms\":4000,\"since_ms\":0,\"clears\":0,\"firmware\":\"0.1.0\",\"clocks\":{\"translated\":4563402752,\"interpreted\":1000},\"entries\":4294967312,"), "the JSON starts with the times and the totals");
	expect(strstr(json, "{\"reason\":\"refused_port\",\"count\":2,\"clocks\":0}") && strstr(json, "{\"reason\":\"interrupt\",\"count\":1,\"clocks\":600}"), "the JSON names the reasons");
	expect(strstr(json, "\"sites\":[{\"address\":987700,\"reason\":\"refused_port\",\"owner\":\"WOLF3D.EXE\",\"count\":2,\"inherited\":0},{\"address\":1911,\"reason\":\"interrupt\",\"owner\":null,\"count\":1,\"inherited\":0}]"), "the JSON lists the sites with their owner");
	expect(strstr(json, "\"programs\":{\"found\":2,\"refused\":2,\"loaded\":1,\"list\":[{\"name\":\"WOLF3D.EXE\",\"functions\":412,\"code_bytes\":90000,\"loaded\":true,\"instructions\":5000000000,\"crc\":\"1234abcd\",\"program_crc\":\"0badf00d\"},"), "the JSON lists the programs");
	expect(strstr(json, "\"interrupts\":{\"deepest\":2,\"irq\":[1,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0]}"), "the JSON lists the interrupt lines");
	expect(bart_stats_panel(&c, panel, sizeof panel) && balanced(panel), "the panel is complete");
	expect(strstr(panel, "{\"meters\":[{\"title\":\"Translated\"") && strstr(panel, "\"facts\":[") && strstr(panel, "\"tables\":[{\"title\":\"Programs\""), "the panel has meters, facts and tables");
	expect(strstr(panel, "[\"000F1234\",\"WOLF3D.EXE\",\"Instruction refused, port\",2,0]"), "the panel lists a site with its possible error");

	const unsigned long long retired = wolf->retired;
	const u32 ran = wolf->ran, lately = wolf->lately, price = wolf->reload_price, native = program_native = 321, tick = program_tick;
	const DosProgram* active = program_active;
	before = *cpu;
	const unsigned wanted = bart_stats_clear();
	bart_publish(cpu, 9000000, atomic_load(&bart.wanted));
	expect(bart_stats_read(&again), "a reader gets the cleared copy");
	expect(wanted == 1 && again.clears == 1 && again.since_ms == 9000 && again.uptime_ms == 9000, "the clearing moves the start of the statistics");
	bool zero = !again.sites && !again.exits && !again.depth;
	for (const uint64_t* v = &again.translated; v < (const uint64_t*)&again.clears; v++) zero &= !*v;
	for (const BartSite* s = bart.live.site; s < bart.live.site + BART_SITES; s++) zero &= !s->count;
	for (u32 i = 0; i < again.programs; i++) zero &= !again.program[i].instructions;
	expect(zero, "the totals, the reasons, the sites and the instructions of the programs are zero after the clearing");
	expect(again.found == 2 && again.loaded == 1 && again.refused == 2 && named(&again, "WOLF3D.EXE") && named(&again, "WOLF3D.EXE")->functions == 412 && named(&again, "WOLF3D.EXE")->code == 90000 && named(&again, "WOLF3D.EXE")->loaded, "the facts of the programs stay");
	expect(wolf->retired == retired && wolf->ran == ran && wolf->lately == lately && wolf->reload_price == price && program_native == native && program_tick == tick && program_active == active && program_slot[0].owner == wolf, "the clearing leaves what decides about loading");
	expect(!memcmp(&before, cpu, sizeof before), "the clearing leaves the Guest's processor as it was");
	wolf->retired += 40;
	bart_calls += 2;
	bart_publish(cpu, 9500000, atomic_load(&bart.wanted));
	expect(bart_stats_read(&again) && again.entries == 2 && named(&again, "WOLF3D.EXE")->instructions == 40, "counting goes on from zero");

	program_slot[0].owner = NULL;
	programs = NULL;
	memset(wolf, 0xee, sizeof *wolf);
	memset(idle, 0xee, sizeof *idle);
	free(wolf);
	free(idle);
	expect(bart_stats_read(&c) && named(&c, "WOLF3D.EXE") && named(&c, "WOLF3D.EXE")->functions == 412, "the copy holds a program after its record is gone");
	bart_publish(cpu, 9900000, atomic_load(&bart.wanted));
	expect(bart_stats_read(&c) && !c.programs && !c.found, "the next copy lists no program");
}

static void the_largest_answers_fit(void) {
	static BartCopy c;
	static char json[BART_JSON_BYTES], panel[PANEL_ROOM];
	memset(&c, 0xff, sizeof c);
	c.programs = BART_PROGRAMS;
	c.sites = BART_TOP;
	for (int i = 0; i < BART_PROGRAMS; i++) memset(c.program[i].name, 'W', BART_NAME - 1), c.program[i].name[BART_NAME - 1] = 0;
	for (int i = 0; i < BART_TOP; i++) c.site[i].reason = BART_EXIT_REFUSED_CODE, c.site[i].owner = 0;
	const size_t text = bart_stats_json(&c, "0123456789012345678901234567890", json, sizeof json), shown = bart_stats_panel(&c, panel, sizeof panel);
	printf("largest JSON %zu of %d bytes, largest panel %zu of %d bytes, copy %zu bytes, live %zu bytes\n", text, BART_JSON_BYTES, shown, PANEL_ROOM, sizeof c, sizeof(BartLive));
	expect(text && balanced(json), "the largest JSON fits its buffer");
	expect(shown && balanced(panel), "the largest panel fits a panel message");
}

static void the_runtime_names_what_it_refuses(CPUI386* cpu) {
	aot_cpu = cpu;
	cpu->flags |= VM;
	bart.live.refusal = 0;
	expect(aot_interrupt(&aot_s, 0x21) == AOT_INTERP && BART_EXIT_REFUSED + bart.live.refusal == BART_EXIT_REFUSED_INT, "a refused INT names its kind");
	cpu->flags &= ~VM;
	cpu->cr0 &= ~1u;
	cpu->next_ip = 0x100;
	bart.live.stop_open = 1;
	bart.live.stop_owner = 3;
	bart.live.stop_at = cpu->seg[SEG_CS].base + 0x100;
	memset(bart.live.reason, 0, sizeof bart.live.reason);
	program_left_outside(cpu, program_resumed(cpu));
	expect(bart.live.reason[BART_EXIT_REAL] == 1 && !bart.live.stop_open, "a stop that resumes at its address outside a program counts by mode");
	bart.live.stop_open = 1;
	bart.live.stop_at = cpu->seg[SEG_CS].base + 0x200;
	program_left_outside(cpu, program_resumed(cpu));
	expect(bart.live.reason[BART_EXIT_INTERRUPT] == 1, "a stop that resumes elsewhere counts as an interrupt");
}

int main(void) {
	CPU_CB* callbacks;
	CPUI386* cpu = cpui386_new(3, calloc(1, 0x110000), 0x110000, &callbacks);
	a_full_set_evicts_its_smallest();
	the_hot_sites_survive();
	interpreted_clocks_go_to_the_reason_before();
	a_reader_never_sees_a_torn_copy();
	the_published_copy(cpu);
	the_largest_answers_fit();
	the_runtime_names_what_it_refuses(cpu);
	printf("statistics: %s\n", wrong ? "wrong" : "ok");
	return wrong != 0;
}
