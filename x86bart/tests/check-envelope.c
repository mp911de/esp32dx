#include "envelope.h"

int main(int argc, char **argv) {
    FILE *f = argc == 3 ? fopen(argv[1], "rb") : NULL;
    if (!f) return 2;
    bool ok = bart_file_sealed(f, (unsigned)atoi(argv[2]));
    fclose(f);
    return !ok;
}
