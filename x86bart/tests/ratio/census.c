#include "aot_gen.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned calls, entries, counts[2][3], limit;
static u8 population[1 << 20];
static bool veto;

static unsigned classify(u32 base, u32 offset, u32 n, int direction, u32 size)
{
    unsigned kind = 2;
    assert(n && size && size <= 4);
    for (; n; n--, offset = (offset + direction * size) & 65535) {
        for (u32 j = 0; j < size; j++) {
            u32 a = base + offset + j;
            unsigned type = a < sizeof population ? population[a] : 0;
            if (type == 1) return 1;
            if (!type) kind = 0;
        }
    }
    return kind;
}

int census_write(int blocked, AotState *s, int rep, u32 base, u32 offset, u32 n, u32 size)
{
    if (blocked) {
        assert(!veto);
        veto = true;
        counts[rep][classify(base - (s->rs << 4), offset, n, s->df, size)]++;
    }
    return blocked;
}

static void done(void)
{
    FILE *out = fopen("sessions", "a");
    assert(out);
    fprintf(out, "%u %u", calls, entries);
    for (unsigned rep = 0; rep < 2; rep++)
        for (unsigned kind = 0; kind < 3; kind++)
            fprintf(out, " %u", counts[rep][kind]);
    fprintf(out, "\n");
    assert(fclose(out) == 0);
}

static u32 emu_call(AotFn *native, AotState *s, u32 label)
{
    static const bool *irq;
    static bool marker;
    if (!calls) {
        FILE *map = fopen("population", "rb");
        assert(map && fread(population, 1, sizeof population, map) == sizeof population);
        fclose(map);
        limit = atoi(getenv("CALL_LIMIT"));
        atexit(done);
    }
    if (s->irq == &marker) s->irq = irq;
    else {
        if (limit && calls >= limit) exit(0);
        entries++;
    }
    calls++;
    veto = false;
    u32 ret = native(s, label);
    assert(!veto || ret == AOT_INTERP);
    irq = s->irq;
    s->irq = &marker;
    return ret;
}
