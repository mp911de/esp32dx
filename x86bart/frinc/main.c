#include <stdio.h>
#include <string.h>
#include "load.h"
#include "unlz.h"

int frinc(int argc, char **argv);

int main(int argc, char **argv)
{
    if (argc == 5 && !strcmp(argv[1], "unlz")) return unlz(argv[2], argv[3], argv[4]);
    if (argc >= 5 && !strcmp(argv[1], "load")) return load(argv[2], argv[3], argv[4], argc - 5, argv + 5);
    if (argc == 3 && !strcmp(argv[1], "driver")) return driver(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "members")) return members(argv[2]);
    return frinc(argc, argv);
}
