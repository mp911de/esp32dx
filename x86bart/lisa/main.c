#include <stdio.h>
#include <string.h>
#include "tier.h"

int main(int argc, char **argv)
{
    if (argc != 5 || strcmp(argv[3], "--tier")) {
        fprintf(stderr, "usage: lisa IN OUT --tier N\n");
        return 2;
    }
    const Tier *tier = tier_find(argv[4]);
    if (!tier) {
        fprintf(stderr, "lisa: unknown tier %s\n", argv[4]);
        return 2;
    }
    char error[512];
    Ir *ir = ir_read(argv[1], error, sizeof error);
    bool done = ir && tier_apply(tier, ir, error, sizeof error) && ir_write(ir, argv[2], error, sizeof error);
    if (!done) fprintf(stderr, "lisa: %s: %s\n", argv[1], error);
    ir_free(ir);
    return done ? 0 : 1;
}
