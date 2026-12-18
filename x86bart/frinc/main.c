#include <stdio.h>
#include <string.h>
#include "unlz.h"

int main(int argc, char **argv)
{
    if (argc == 5 && !strcmp(argv[1], "unlz")) return unlz(argv[2], argv[3], argv[4]);
    fprintf(stderr, "usage: frinc unlz IN IMAGE RELOCATIONS\n");
    return 2;
}
