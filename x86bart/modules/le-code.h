#pragma once

#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

typedef int (*LeFullEntry)(LeFrame *, const uint8_t *, uint32_t);

static LeFullEntry lef_host(const char *module)
{
    char path[160];
    snprintf(path, sizeof(path), "%s.host", module);
    FILE *file = fopen(path, "rb");
    uint32_t entry = 0;
    long size = file && fread(&entry, 1, 4, file) == 4 && !fseek(file, 0, SEEK_END) ? ftell(file) - 4 : 0;
    uint8_t *read = size > 0 && entry < (uint32_t)size && !fseek(file, 4, SEEK_SET) ? malloc((size_t)size) : NULL;
    uint8_t *code = read && fread(read, 1, (size_t)size, file) == (size_t)size
                   ? mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0)
                   : MAP_FAILED;
    if (code != MAP_FAILED) {
        pthread_jit_write_protect_np(0);
        memcpy(code, read, (size_t)size);
        pthread_jit_write_protect_np(1);
        sys_icache_invalidate(code, (size_t)size);
    }
    free(read);
    if (file)
        fclose(file);
    return code != MAP_FAILED ? (LeFullEntry)(code + entry) : NULL;
}
