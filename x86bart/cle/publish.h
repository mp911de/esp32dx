#ifndef BART_PUBLISH_H
#define BART_PUBLISH_H

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    FILE *file;
    const char *path;
    char *temporary;
} Publish;

static inline bool publish_open(Publish *p, const char *path)
{
    struct stat st;
    p->path = path;
    p->temporary = NULL;
    if (!stat(path, &st) && !S_ISREG(st.st_mode)) {
        p->file = fopen(path, "wb");
        return p->file != NULL;
    }
    size_t size = strlen(path) + 32;
    p->temporary = malloc(size);
    if (!p->temporary) abort();
    snprintf(p->temporary, size, "%s.%ld.tmp", path, (long)getpid());
    p->file = fopen(p->temporary, "wbx");
    if (!p->file) free(p->temporary);
    return p->file != NULL;
}

static inline bool publish_close(Publish *p, bool written)
{
    if (ferror(p->file)) written = false;
    if (fclose(p->file)) written = false;
    if (p->temporary) {
        if (written && rename(p->temporary, p->path)) written = false;
        if (!written) remove(p->temporary);
        free(p->temporary);
    }
    return written;
}

#endif
