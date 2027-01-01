#ifndef BART_DIRECT_H
#define BART_DIRECT_H

#include "bartfile.h"
#include "ir.h"

typedef struct {
    uint8_t *data;
    uint32_t size, room;
} Stream;

typedef struct {
    bool timer_clock;
    uint32_t nblock, ninsn, nbody;
    long grown;
    Stream stream[BARTFILE_STREAMS];
} DirectMap;

void stream_byte(Stream *s, unsigned byte);
void stream_number(Stream *s, uint32_t v);

const char *direct_emit(Ir *ir, const uint8_t *const *segment, const int *function, const char *work, long room, long spare, DirectMap *out);
const char *compiled_emit(Ir *ir, const uint8_t *const *segment, int *function, uint8_t *entry, int *first, const char *work);
const char *compiled_enter(const Ir *ir, const int *function, const uint8_t *entry, const int *first, const uint8_t *left, const char *work, DirectMap *out);

#endif
