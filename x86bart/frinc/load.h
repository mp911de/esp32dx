#ifndef BART_LOAD_H
#define BART_LOAD_H

#include <stdbool.h>

int export_loaded_image(const char *input, const char *image, const char *layout, int nflag, char **flag);
int print_driver_entries(const char *input, bool mz);
int print_members(const char *input);

#endif
