#ifndef BARTFILE_DOS_H
#define BARTFILE_DOS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bartfile.h"

enum { BARTFILE_FIXUP_STRIDE = 64, BARTFILE_COVER_STRIDE = 32, BARTFILE_LIVE_STRIDE = 32, BARTFILE_SLOTS = 256 };
#ifndef BARTFILE_ANSWERS
#define BARTFILE_ANSWERS 0
#endif
#ifndef BARTFILE_STRIDE
#define BARTFILE_STRIDE 30
#endif
enum { BARTFILE_ADDRESSES = 32, BARTFILE_GAPS = 8, BARTFILE_SMALLER = 100, BARTFILE_STRIDE_MOST = 50 };

typedef struct {
    uint32_t key, bank, function;
    bool inner, interpreted, checked, counted;
} BartfileBlock;

typedef struct {
    const uint8_t *at, *end;
    uint32_t n;
    bool bad, flat;
} BartfileReader;

typedef struct {
    uint32_t key, bank, insn, functions, left;
    BartfileReader starts, lengths;
    uint32_t bytes;
    bool bad;
} BartfileWalk;

typedef struct {
    uint32_t key;
    uint32_t bank : 20, first : 12;
    uint32_t insn : 18, function_low : 4, left : 10;
    uint32_t lengths : 20, function : 12;
    uint32_t starts : 24, more : 8;
} BartfilePoint;

typedef uint32_t BartfileStep;

typedef struct {
    uint32_t value, offset;
} BartfileMark;

typedef struct {
    uint16_t end;
    uint8_t what;
} BartfileBody;

typedef struct {
    uint32_t low : 3, key : 29;
    uint32_t bank : 20, high : 12;
} BartfileEntry;

typedef struct {
    uint32_t bank, ip : 20, steps : 12;
} BartfileUnit;

typedef struct {
    uint32_t from, to;
} BartfileGap;

typedef struct {
    BartfileHeader head;
    BartfileDos dos;
    const uint8_t *row, *crc, *bank, *stream[BARTFILE_STREAMS + 1];
    uint32_t word[BARTFILE_WORDS], low, high, nentry, nfixup, bytes, at, room, rooms, banks, tables;
    uint8_t *slot, *near;
    BartfilePoint *point;
    BartfileStep *step;
    BartfileBody *body;
    BartfileMark *fixup, *cover, *live;
    BartfileEntry *entry;
    BartfileUnit *unit;
    BartfileGap *gap;
    uint32_t npoint, nstep, nbody, nrun, ncover, nlive, sets, calls[3], last, stride, built;
    bool lent, timer_clock;
} BartfileProgram;

typedef struct {
    const BartfileProgram *p;
    BartfileWalk walk;
    BartfileReader cover, live;
    uint32_t function, covering, from[2], to[2], rest, end, hole[2];
    bool have[2];
} BartfileRanges;

uint32_t bartfile_dos_offset(const BartfileProgram *p, uint32_t key);
uint32_t bartfile_dos_segment(const BartfileProgram *p, uint32_t key);
uint32_t bartfile_dos_place(const BartfileProgram *p, uint32_t key);
const char *bartfile_dos_read(const uint8_t *data, size_t size, BartfileProgram *out);
const char *bartfile_dos_join(const uint8_t *data, const uint8_t *bank, size_t size, BartfileProgram *out);
void bartfile_dos_free(BartfileProgram *p);
BartfileWalk bartfile_dos_walk(const BartfileProgram *p);
bool bartfile_dos_next(const BartfileProgram *p, BartfileWalk *w, BartfileBlock *out);
bool bartfile_dos_before(const BartfileProgram *p, uint32_t key, BartfileBlock *out);
bool bartfile_dos_find(const BartfileProgram *p, uint32_t key, BartfileBlock *out);
enum { BARTFILE_BUILT = 0xffff0000u };
static inline bool bartfile_dos_built(const BartfileProgram *p, uint32_t key) { return p->dos.kind == BARTFILE_PARAGRAPH && key == (uint32_t)BARTFILE_BUILT; }
bool bartfile_dos_entry(const BartfileProgram *p, uint32_t key, uint32_t *bank, uint32_t *function);
int bartfile_dos_unit(const BartfileProgram *p, uint32_t bank, uint32_t *steps);
int bartfile_dos_ip(const BartfileProgram *p, uint32_t bank, uint32_t *steps);
BartfileRanges bartfile_dos_ranges(const BartfileProgram *p, uint32_t function);
bool bartfile_dos_range(BartfileRanges *r, uint32_t *from, uint32_t *bytes);
uint32_t bartfile_dos_fixup(const BartfileProgram *p, uint32_t from, BartfileReader *out);
bool bartfile_dos_fixups(BartfileReader *r, uint32_t *at);
uint32_t bartfile_dos_sum(const BartfileProgram *p, uint32_t crc, uint32_t from, uint32_t bytes, const uint8_t *program, const uint32_t *moved);
bool bartfile_dos_live(const BartfileProgram *p, uint32_t from, uint32_t to);
uint32_t bartfile_dos_split(const BartfileProgram *p, uint32_t at);
bool bartfile_dos_anchor(const BartfileProgram *p, uint32_t segment, uint32_t object, uint32_t *at, uint32_t *value);
uint32_t bartfile_dos_crc(const BartfileProgram *p, uint32_t function);
bool bartfile_dos_same(const BartfileProgram *p, uint32_t function, const uint8_t *program, uint32_t size, const uint32_t *moved);

#endif
