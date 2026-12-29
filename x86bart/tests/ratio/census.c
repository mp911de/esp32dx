#include "aot_gen.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

enum byte_kind { UNKNOWN_BYTE, CODE_BYTE, DATA_BYTE, BYTE_KINDS };

static unsigned calls, entries, counts[2][BYTE_KINDS], limit;
static u8 population[1 << 20];
static bool veto;

static enum byte_kind classify(u32 base, u32 offset, u32 n, int direction, u32 size)
{
    enum byte_kind kind = DATA_BYTE;
    assert(n && size && size <= 4);
    for (; n; n--, offset = (offset + direction * size) & 65535) {
        for (u32 j = 0; j < size; j++) {
            u32 a = base + offset + j;
            enum byte_kind type = a < sizeof population ? population[a] : UNKNOWN_BYTE;
            if (type == CODE_BYTE) return CODE_BYTE;
            if (type == UNKNOWN_BYTE) kind = UNKNOWN_BYTE;
        }
    }
    return kind;
}

u32 census_write(u32 blocked, AotState *s, int rep, u32 base, u32 offset, u32 n, u32 size)
{
    if (blocked) {
        assert(!veto);
        veto = true;
        counts[rep][classify(base - (s->rs << 4), offset, n, s->df, size)]++;
    }
    return blocked;
}

u32 census_repeat(u32 blocked, AotState *s, u32 op)
{
    const u32 kind = op & 255, n = lo16(s->r[1]);
    if (n && (kind == 0xa4 || kind == 0xaa)) census_write(blocked, s, 1, s->base[0], lo16(s->r[7]), n, op >> 8 & 15);
    return blocked;
}

static void write_session(void)
{
    FILE *out = fopen("sessions", "a");
    assert(out);
    fprintf(out, "%u %u", calls, entries);
    for (unsigned rep = 0; rep < 2; rep++)
        for (unsigned kind = 0; kind < BYTE_KINDS; kind++)
            fprintf(out, " %u", counts[rep][kind]);
    fprintf(out, "\n");
    assert(fclose(out) == 0);
}

static u32 count_call(AotFn *native, AotState *s, u32 label)
{
    enum { CHAINED = 1u << 31 };
    if (!calls) {
        FILE *map = fopen("population", "rb");
        assert(map && fread(population, 1, sizeof population, map) == sizeof population);
        fclose(map);
        limit = atoi(getenv("CALL_LIMIT"));
        atexit(write_session);
    }
    if (s->ram_end & CHAINED) s->ram_end ^= CHAINED;
    else {
        if (limit && calls >= limit) exit(0);
        entries++;
    }
    calls++;
    veto = false;
    u32 ret = native(s, label);
    assert(!veto || ret == AOT_INTERP);
    s->ram_end |= CHAINED;
    return ret;
}
