#include <setjmp.h>
#include "clets-test.h"

static jmp_buf stopped;
static char why[200];

#define fail(...) (snprintf(why, sizeof why, __VA_ARGS__), longjmp(stopped, 1))
#define main glue_main
#include "glue.c"

enum { PAGES_HELD, FLAT, FAULTS };

typedef struct {
	u32 raised, delivered, r[8], flags, memory, rest;
} Late;

const char* late_run(int interrupt, int slice, u32 level, Late* out) {
	if (setjmp(stopped)) return why;
	if (the->code == flat_bytes) {
		const Result r = run_program(slice, interrupt);
		if (!r.finished) return "the program does not finish";
		*out = (Late){r.raised, r.delivered, .flags = r.flags, .memory = cle_crc32(0, r.program, sizeof r.program)};
		memcpy(out->r, r.r, sizeof out->r);
	} else {
		const Pages r = the->user ? run_user(slice, interrupt, level) : run_held(slice, interrupt);
		*out = (Late){r.raised, r.delivered, .flags = r.flags, .memory = r.memory};
		memcpy(out->r, r.r, sizeof out->r);
		out->rest = cle_crc32(0, (const u8*)&r + offsetof(Pages, entry), offsetof(Pages, delivered) - offsetof(Pages, entry));
	}
	return NULL;
}

const char* late_open(int program, char** tools, u32* limit) {
	Late now;
	if (setjmp(stopped)) return why;
	memory = reserve();
	the = program == PAGES_HELD ? &holding : program == FAULTS ? &faulting : cases;
	while (program == FLAT && the->code != flat_bytes) the++;
	if (program == PAGES_HELD) prepare_held();
	else new_cpu(), protect();
	if (!tools) return NULL;
	translate_flat(tools);
	*limit = late_limit;
	for (int i = 0; i < 64; i++) if (late_run(-1, SLICE, 3, &now)) return why;
	return bart_calls ? NULL : "the program is not recognised";
}
