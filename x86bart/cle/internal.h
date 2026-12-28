#ifndef BART_CLE_INTERNAL_H
#define BART_CLE_INTERNAL_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cle.h"

#define CLE_CONVENTIONAL 0xa0000u

static inline int cle_fail(char error[CLE_ERROR], const char *what)
{
    snprintf(error, CLE_ERROR, "%s", what);
    return -1;
}

static inline unsigned cle_u16(const uint8_t *at)
{
    return at[0] | (unsigned)at[1] << 8;
}

static inline uint8_t *cle_alloc(size_t size)
{
    uint8_t *data = calloc(size ? size : 1, 1);
    if (!data) abort();
    return data;
}

static inline void cle_push(struct cle_image *image, uint32_t fixup)
{
    if (image->nfixup == image->room) {
        image->room = image->room ? image->room * 2 : 64;
        image->fixup = realloc(image->fixup, image->room * sizeof *image->fixup);
        if (!image->fixup) abort();
    }
    image->fixup[image->nfixup++] = fixup;
}

enum cle_unpack_result { CLE_UNPACK_REJECTED = -1, CLE_NOT_PACKED = 0, CLE_UNPACKED = 1 };

int cle_pklite(const uint8_t *data, size_t size, size_t header, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_exepack(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_slr(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);

#endif
