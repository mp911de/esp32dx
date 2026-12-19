#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include "file.h"

#define FILE_LIMIT 0x10000000u

uint8_t *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *data = NULL;
    size_t length = 0, got;
    do {
        data = realloc(data, length + 65536);
        if (!data) abort();
        got = fread(data + length, 1, 65536, f);
        length += got;
    } while (got && length < FILE_LIMIT);
    bool broken = ferror(f) || got;
    fclose(f);
    if (broken) { free(data); errno = EIO; return NULL; }
    *size = length;
    return data;
}

bool write_file(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    bool written = f && fwrite(data, 1, size, f) == size;
    if (f && fclose(f)) written = false;
    return written;
}
