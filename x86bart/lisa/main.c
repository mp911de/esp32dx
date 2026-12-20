#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tier.h"

int main(int argc, char **argv)
{
    unsigned long base = 0;
    bool fill = argc == 7 && !strcmp(argv[5], "--base");
    if (fill) {
        char *end;
        base = strtoul(argv[6], &end, 0);
        if (!*argv[6] || *end || base > 0xffff) {
            fprintf(stderr, "lisa: bad segment %s\n", argv[6]);
            return 2;
        }
    }
    if (!(argc == 5 || fill) || strcmp(argv[3], "--tier")) {
        fprintf(stderr, "usage: lisa IN OUT --tier N [--base SEGMENT]\n");
        return 2;
    }
    const Tier *tier = tier_find(argv[4]);
    if (!tier) {
        fprintf(stderr, "lisa: unknown tier %s\n", argv[4]);
        return 2;
    }
    char error[512];
    Ir *ir = ir_read(argv[1], error, sizeof error);
    bool done = ir && tier_apply(tier, ir, error, sizeof error) &&
        (!fill || ir_fill(ir, (unsigned)base, error, sizeof error)) && ir_write(ir, argv[2], error, sizeof error);
    if (!done) fprintf(stderr, "lisa: %s: %s\n", argv[1], error);
    ir_free(ir);
    return done ? 0 : 1;
}
