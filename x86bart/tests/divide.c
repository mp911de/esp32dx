#include <stdio.h>

#include "aot_gen.h"

#define F(fn, lo, hi)
#define E(key, fn, label) {key, aot_f##fn, label},
static const struct {
	u32 key;
	AotFn* call;
	u32 label;
} routes[] = {
#include "aot_tab.inc"
};

static int divide_restart_fails(u32 start, u32 divisor, u32 end) {
	AotState s = {.r = {[0] = 100, [1] = 7, [3] = divisor},
				  .eip = start,
				  .steps = 100,
				  .df = 1};
	for (unsigned i = 0; i < sizeof routes / sizeof *routes; i++) {
		if (routes[i].key == (0x10000000 | start) &&
			routes[i].call(&s, routes[i].label) == AOT_INTERP &&
			s.eip == start) {
			s.r[1]++;
			s.eip++;
		}
	}
	if (s.r[1] == 8 && s.eip == end) {
		return 0;
	}
	printf(
		"block %x, divisor %u: the instruction before the divide ran %u times, "
		"IP %x, expected 1 and %x\n",
		start, divisor, s.r[1] - 7, s.eip, end);
	return 1;
}

int main(void) {
	return divide_restart_fails(0x100, 0, 0x101) + divide_restart_fails(0x200, 0, 0x201) +
		   divide_restart_fails(0x100, 5, 0x103) + divide_restart_fails(0x200, 5, 0x203);
}
