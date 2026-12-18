#include <stdio.h>
#include "qgen.h"

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "usage: qgen-emit IR OUTDIR\n"); return 2; }
    return qgen_emit(argv[1], argv[2]);
}
