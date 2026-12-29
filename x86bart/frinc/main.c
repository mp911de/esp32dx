#include <string.h>
#include "cli.h"
#include "load.h"
#include "unlz.h"

int frinc(int argc, char **argv);

static int run(int argc, char **argv)
{
    if (argc == 5 && !strcmp(argv[1], "unlz")) return unlz(argv[2], argv[3], argv[4]);
    if (argc >= 5 && !strcmp(argv[1], "load")) return export_loaded_image(argv[2], argv[3], argv[4], argc - 5, argv + 5);
    if (argc == 3 && !strcmp(argv[1], "driver")) return print_driver_entries(argv[2], false);
    if (argc == 4 && !strcmp(argv[1], "driver") && !strcmp(argv[2], "--mz")) return print_driver_entries(argv[3], true);
    if (argc == 3 && !strcmp(argv[1], "members")) return print_members(argv[2]);
    return frinc(argc, argv);
}

int main(int argc, char **argv)
{
    return argc == 2 && !strcmp(argv[1], "each") ? cli_batch(argv[0], run) : run(argc, argv);
}
