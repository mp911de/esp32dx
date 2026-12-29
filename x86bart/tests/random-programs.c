#define main glue_main
#include "glue.c"
#undef main

enum { DATA_BYTES = 0x1000, FIELDS = 11, SNIPPETS = 0x6000 / (4 * FIELDS), WARM = 20, SEARCHED = 200, CLOCK_PORT = 0x300 };
static const char* const field[FIELDS] = {"EAX", "ECX", "EDX", "EBX", "EBP", "ESI", "EDI", "ESP", "flags", "fault", "clock"};

typedef struct {
	u8 data[DATA_BYTES];
	u32 log[SNIPPETS][FIELDS], clocks, interpreted;
	bool finished;
} Run;

static u8 first_data[DATA_BYTES];
static unsigned long started;

static u32 read_clock(void* o, int port) { return (u32)((unsigned long)cpu->cycle - started); }

static void run_random(Run* r, u32 slice) {
	u8* const data = memory + (the->flat ? 0x5f000 : 0x17000);
	start();
	memcpy(data, first_data, sizeof r->data);
	memset(data + sizeof r->data, 0, sizeof r->log);
	bart_note_write((u32)(data - memory), sizeof r->data + sizeof r->log);
	started = (unsigned long)cpu->cycle;
	const u64 before = insns_interp;
	for (u32 left = 1 << 18; left && cpu->next_ip != the->finish && !cpu->shutdown; left--) cpui386_step(cpu, (int)slice);
	r->finished = cpu->next_ip == the->finish;
	r->clocks = read_clock(NULL, CLOCK_PORT);
	r->interpreted = (u32)(insns_interp - before);
	memcpy(r->data, data, sizeof r->data);
	memcpy(r->log, data + sizeof r->data, sizeof r->log);
}

static bool same_run(const char* name, u32 slice, const Run* want, const Run* got) {
	u32 differ = 0;
	if (!want->finished || !got->finished) return printf("%s, slice %u: the program stops at %x\n", name, slice, cpu->next_ip), false;
	for (u32 i = 0; i < SNIPPETS; i++)
		for (int k = 0; k < FIELDS; k++)
			if (got->log[i][k] != want->log[i][k] && differ++ < FIELDS) printf("%s, slice %u, snippet %u: %s %08x, the interpreter %08x\n", name, slice, i, field[k], got->log[i][k], want->log[i][k]);
	for (u32 i = 0; i < DATA_BYTES; i++)
		if (got->data[i] != want->data[i] && differ++ < FIELDS) printf("%s, slice %u: DATA+%x is %02x, the interpreter %02x\n", name, slice, i, got->data[i], want->data[i]);
	return !differ;
}

int main(int argc, char** argv) {
	static const u32 slices[] = {4000, 1000000, 1, 2, 3, 5, 7, 11, 13, 64, 100};
	static u8 code[0x8000];
	static Run want, got;
	static struct Case c = {.name = "random", .segment = 0x1000, .base = 0x10100, .ip = 0x100, .stack = 0xff00};
	if (argc != 5) fail("Usage: random-programs CLETS QGEN FRINC FILE");
	the = &c;
	c.file = argv[4];
	c.code = code;
	c.size = (u32)read_bytes("code.bin", code, sizeof code);
	c.flat = strstr(argv[4], ".386") != NULL;
	if (c.flat) c.segment = 0, c.base = c.ip = 0x20000, c.stack = 0x5e000;
	c.finish = c.ip + c.size - 2;
	u32 x = 12345;
	for (u32 i = 0; i < DATA_BYTES; i++) {
		x = x * 1103515245 + 12345;
		first_data[i] = x >> 24 & 3 ? x >> 16 : (x >> 24 & 4 ? 0xff : 0);
	}
	memory = reserve();
	new_cpu()->io_read32 = read_clock;
	cpu->fpu = NULL;
	if (c.flat) protect();
	run_random(&want, 4000);
	run_random(&got, 1);
	if (!same_run("interpreter", 1, &want, &got)) return 1;
	run(0, c.flat ? (char*[]){argv[1], "--format", "le", argv[4], NULL} : (char*[]){argv[1], argv[4], NULL});
	char cle[32];
	snprintf(cle, sizeof cle, "%s.cle", argv[4]);
	run(0, (char*[]){argv[2], cle, "-o", "random.ir", NULL});
	run(0, (char*[]){argv[3], "--backend=direct", cle, "random.ir", "-o", "random.bart", NULL});
	find_programs();
	for (int i = 0; i < SEARCHED && !bart_calls; i++) run_random(&got, 4000);
	if (!bart_calls) fail("the reader refuses the Bartfile");
	for (int i = 0; i < WARM; i++) run_random(&got, 4000);
	bool good = true;
	for (u32 i = 0; i < sizeof slices / sizeof *slices; i++) {
		run_random(&got, slices[i]);
		good &= same_run("translated", slices[i], &want, &got);
	}
	printf("%u of %u interpreted\n", got.interpreted, want.interpreted);
	return !good;
}
