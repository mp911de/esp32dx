#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "qgen.h"

int main(int argc, char **argv)
{
    long base = -1;
    if (argc == 5 && !strcmp(argv[3], "--base")) {
        char *end;
        unsigned long value = strtoul(argv[4], &end, 0);
        if (*argv[4] && !*end && value <= 0xffff) base = (long)value;
    }
    if (argc != 3 && base < 0) { fprintf(stderr, "usage: qgen-emit IR OUTDIR [--base SEGMENT]\n"); return 2; }
    return qgen_emit(argv[1], argv[2], base, false, NULL);
}
