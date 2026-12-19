#ifndef BART_FILE_H
#define BART_FILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

uint8_t *read_file(const char *path, size_t *size);
bool write_file(const char *path, const void *data, size_t size);

#endif
