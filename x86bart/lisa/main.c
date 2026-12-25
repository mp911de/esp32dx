#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tier.h"

int main(int argc, char** argv) {
	unsigned long base = 0;
	bool fill = argc == 7 && !strcmp(argv[5], "--base");
	if (fill) {
		char* end = NULL;
		base = strtoul(argv[6], &end, 0);
		if (!*argv[6] || *end || base > 0xffff) {
			(void)fprintf(stderr, "lisa: bad segment %s\n", argv[6]);
			return 2;
		}
	}
	bool stacked = (argc == 5 || fill) && !strcmp(argv[3], "--passes");
	if (!(argc == 5 || fill) || (!stacked && strcmp(argv[3], "--tier"))) {
		(void)fprintf(
			stderr,
			"usage: lisa IN OUT --tier NAME | --passes NAME[,NAME...] [--base "
			"SEGMENT]\n");
		return 2;
	}
	char error[512];
	const char* name = strcmp(argv[4], "0") ? argv[4] : "none";
	Tier* tier =
		stacked ? tier_build(argv[4], error, sizeof error) : tier_find(name);
	if (!tier) {
		if (stacked) {
			(void)fprintf(stderr, "lisa: %s\n", error);
		} else {
			(void)fprintf(stderr, "lisa: unknown tier %s\n", argv[4]);
		}
		return 2;
	}
	Ir* ir = ir_read(argv[1], error, sizeof error);
	bool done = ir && tier_apply(tier, ir, error, sizeof error) &&
				(!fill || ir_fill(ir, (unsigned)base, error, sizeof error)) &&
				ir_write(ir, argv[2], error, sizeof error);
	if (!done) {
		(void)fprintf(stderr, "lisa: %s: %s\n", argv[1], error);
	}
	ir_free(ir);
	tier_free(tier);
	return done ? 0 : 1;
}
