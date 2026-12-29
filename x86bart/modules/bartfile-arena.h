#pragma once
#include <stdio.h>
#include <string.h>
#include "bartfile-dos.h"
#include "cle.h"

enum { ARENA_PAGE = 0x10000, ARENA_PAGES = 31, ARENA_CHUNK = 16384, ARENA_GRAIN = 1024, ARENA_FROM = ARENA_GRAIN + 8 * BARTFILE_LINEAR_PAGES, ARENA_EDGE = 0x100000 };

static inline uint32_t arena_round(uint32_t bytes) { return (bytes + ARENA_GRAIN - 1) & ~(ARENA_GRAIN - 1u); }
void *bart_calloc(size_t n, size_t size);
void bart_calloc_free(void *memory);
uint32_t bart_calloc_used(void);

#if !defined(BUILD_ESP32) || defined(ARENA_OWNER)
static uint8_t *arena, *arena_start, *arena_at, *arena_end;

void *bart_calloc(size_t n, size_t size)
{
    const size_t bytes = (n * size + 15) & ~(size_t)15;
    if (!arena_at || bytes > (size_t)(arena_end - arena_at)) return NULL;
    void *memory = memset(arena_at, 0, bytes);
    arena_at += bytes;
    return memory;
}

void bart_calloc_free(void *memory) { (void)memory; }

uint32_t bart_calloc_used(void) { return (uint32_t)(arena_at - arena_start); }

static bool arena_fill(FILE *f, uint8_t *to, uint32_t bytes)
{
    for (uint32_t done = 0, n; done < bytes; done += n) {
        n = bytes - done < ARENA_CHUNK ? bytes - done : ARENA_CHUNK;
        if (fread(to + done, 1, n, f) != n) return false;
    }
    return true;
}

static const char *arena_read(const char *path, BartfileProgram *p)
{
    const uint32_t room = p->room;
    uint32_t rooms = p->rooms, banks = p->banks;
    const uint32_t stride = p->stride;
    memset(p, 0, sizeof *p);
    FILE *f = arena ? fopen(path, "rb") : NULL;
    BartfileHeader h;
    const char *why = !f || fread(&h, 1, sizeof h, f) != sizeof h || h.magic != BARTFILE_MAGIC || h.bank > h.size ? "cannot read the file" : NULL;
    if (!why && !banks && h.bank <= rooms && arena_round(h.bank) <= rooms) {
        banks = arena_round(h.bank);
        rooms -= banks;
    }
    if (!why && (h.bank > banks || h.size - h.bank > rooms)) why = "too large for the arena";
    if (!why) {
        const uint32_t rest = h.size - h.bank;
        uint8_t *const start = arena + room, *const file = start + ((rooms - rest) & ~15u), *const bank = start + rooms;
        if (fseek(f, 0, SEEK_SET) || !arena_fill(f, file, rest) || !arena_fill(f, bank, h.bank) || fgetc(f) != EOF) why = "cannot read the file";
        else {
            memset(bank + h.bank, 0, banks - h.bank);
            arena_start = arena_at = start;
            arena_end = file;
            p->stride = stride;
            why = bartfile_dos_join(file, bank, h.size, p);
            p->tables = bart_calloc_used();
        }
    }
    if (f) fclose(f);
    p->room = room;
    p->rooms = rooms;
    p->banks = banks;
    return why;
}

static void arena_shift(const BartfileProgram *p)
{
    uint8_t *const bank = arena + p->room + p->rooms;
    for (uint32_t i = 0; i < p->word[BARTFILE_CODE]; i += i == 4 * BARTFILE_WORDS - 4 ? BARTFILE_JUMPS - i : 4) {
        const uint32_t to = cle_u32(bank + i), moved = to + p->at;
        if (to) memcpy(bank + i, &moved, sizeof moved);
    }
}
#endif
