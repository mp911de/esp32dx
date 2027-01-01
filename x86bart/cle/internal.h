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

enum cle_stream_state { CLE_REFILL, CLE_HAS_BITS, CLE_TRUNCATED };

struct cle_stream {
    const uint8_t *data;
    size_t size, at;
    uint32_t bits;
    unsigned remaining;
    enum cle_stream_state state;
};

enum cle_token { CLE_LITERAL, CLE_MATCH, CLE_CONTROL, CLE_END };
enum cle_walk { CLE_WALK_SEGMENT, CLE_WALK_STEP, CLE_WALK_END };
enum cle_stage { CLE_RUNNING, CLE_FAILED };

static inline enum cle_stage cle_stage(const char *why)
{
    return why ? CLE_FAILED : CLE_RUNNING;
}

static inline bool cle_truncated(const struct cle_stream *s)
{
    return s->state == CLE_TRUNCATED;
}

static inline unsigned cle_byte(struct cle_stream *s)
{
    if (s->at >= s->size) { s->state = CLE_TRUNCATED; return 0; }
    return s->data[s->at++];
}

static inline unsigned cle_word(struct cle_stream *s)
{
    unsigned low = cle_byte(s);
    return low | cle_byte(s) << 8;
}

static inline void cle_load(struct cle_stream *s, uint32_t bits, unsigned width)
{
    s->bits = bits;
    s->remaining = width;
    if (s->state == CLE_REFILL) s->state = CLE_HAS_BITS;
}

static inline void cle_load_word(struct cle_stream *s)
{
    cle_load(s, cle_word(s), 16);
}

static inline void cle_spend_bit(struct cle_stream *s)
{
    if (!--s->remaining && s->state == CLE_HAS_BITS) s->state = CLE_REFILL;
}

static inline unsigned cle_bit(struct cle_stream *s)
{
    unsigned value = s->bits & 1;
    s->bits >>= 1;
    cle_spend_bit(s);
    if (s->state == CLE_REFILL) cle_load_word(s);
    return value;
}

static inline unsigned cle_high_bit(struct cle_stream *s, unsigned width)
{
    unsigned value = s->bits >> (width - 1) & 1;
    s->bits <<= 1;
    cle_spend_bit(s);
    return value;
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

enum cle_unpack_result cle_unpack_lzexe_image(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);
bool cle_is_pklite_image(const struct cle_image *in);
enum cle_unpack_result cle_unpack_pklite(const uint8_t *data, size_t size, size_t header, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_pklite_com(const uint8_t *data, size_t size, struct cle_image *out, char error[CLE_ERROR]);
size_t cle_diet_stream_at(const uint8_t *data, size_t size);
enum cle_unpack_result cle_unpack_diet(const uint8_t *data, size_t size, bool *mz, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_upx(const uint8_t *body, size_t size, size_t entry, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_apack(const uint8_t *data, size_t size, bool com, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_wwpack(const uint8_t *body, size_t size, unsigned cs, unsigned ip, struct cle_image *out,
               char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_ainexe(const uint8_t *body, size_t size, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_ainexe_image(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_ucexe(const uint8_t *body, size_t size, unsigned cs, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_ucexe_image(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_exepack(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);
bool cle_pmw1_unpack(const uint8_t *in, size_t size, uint8_t *out, size_t room);
const char *cle_lzma(const uint8_t *data, size_t size, unsigned lc, unsigned lp, unsigned pb, uint8_t *out,
                     size_t unpacked);
enum cle_unpack_result cle_unpack_propack(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);
enum cle_unpack_result cle_unpack_slr(const struct cle_image *in, struct cle_image *out, char error[CLE_ERROR]);
size_t cle_causeway_at(const uint8_t *data, size_t size);
const char *cle_causeway(const uint8_t *data, size_t size, size_t at, struct cle_segments *out);

#endif
