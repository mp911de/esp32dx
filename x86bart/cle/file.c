#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include "file.h"

#define FILE_LIMIT 0x10000000u

uint8_t *read_stream(FILE *f, size_t *size)
{
    uint8_t *data = NULL;
    size_t length = 0, got;
    do {
        data = realloc(data, length + 65536);
        if (!data) abort();
        got = fread(data + length, 1, 65536, f);
        length += got;
    } while (got && length < FILE_LIMIT);
    if (ferror(f) || got) {
        free(data);
        errno = EIO;
        return NULL;
    }
    *size = length;
    return data;
}

uint8_t *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *data = read_stream(f, size);
    fclose(f);
    return data;
}

bool write_file(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    bool written = f && fwrite(data, 1, size, f) == size;
    if (f && fclose(f)) written = false;
    return written;
}
