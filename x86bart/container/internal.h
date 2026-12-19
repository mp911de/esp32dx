#ifndef BART_CONTAINER_INTERNAL_H
#define BART_CONTAINER_INTERNAL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "container.h"

#define BC_CONVENTIONAL 0xa0000u

static inline int bc_fail(char error[BC_ERROR], const char *what)
{
    snprintf(error, BC_ERROR, "%s", what);
    return -1;
}

static inline unsigned bc_u16(const uint8_t *at)
{
    return at[0] | (unsigned)at[1] << 8;
}

static inline uint32_t bc_u32(const uint8_t *at)
{
    return bc_u16(at) | (uint32_t)bc_u16(at + 2) << 16;
}

static inline uint8_t *bc_alloc(size_t size)
{
    uint8_t *data = calloc(size ? size : 1, 1);
    if (!data) abort();
    return data;
}

static inline void bc_push(struct bc_image *image, uint32_t fixup)
{
    if (image->nfixup == image->room) {
        image->room = image->room ? image->room * 2 : 64;
        image->fixup = realloc(image->fixup, image->room * sizeof *image->fixup);
        if (!image->fixup) abort();
    }
    image->fixup[image->nfixup++] = fixup;
}

int bc_pklite(const uint8_t *data, size_t size, size_t header, struct bc_image *out, char error[BC_ERROR]);
int bc_exepack(const struct bc_image *in, struct bc_image *out, char error[BC_ERROR]);
int bc_slr(const struct bc_image *in, struct bc_image *out, char error[BC_ERROR]);

#endif
